import os
import re
import signal
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path

matrix_binary = Path(sys.argv[1])
stress_binary = Path(sys.argv[2]) if len(sys.argv) > 2 else None
ATTACHERS = int(os.environ.get("DSM_TEST_ATTACHERS", "3"))


def free_ports(count):
    sockets = []
    try:
        for _ in range(count):
            probe = socket.socket()
            probe.bind(("127.0.0.1", 0))
            sockets.append(probe)
        return [probe.getsockname()[1] for probe in sockets]
    finally:
        for probe in sockets:
            probe.close()


def write_config(path, name, port, bootstrap="", addresses="", memory_size="8388608"):
    path.write_text("\n".join([
        f"node_name={name}",
        f"memory_size={memory_size}",
        "page_size=4096",
        "bind_address=127.0.0.1",
        f"tcp_port={port}",
        "heartbeat_port=0",
        f"bootstrap_nodes={bootstrap}",
        f"node_addresses={addresses}",
        "interval_ms=200",
        "timeout_ms=1000",
        "worker_count=2",
        "max_connections=32",
        "request_timeout_ms=2000",
        "",
    ]))


def region_line(path, timeout=20):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        match = re.search(r"^\[\w+\] region=(\d+) owner=(\d+)", path.read_text(), re.MULTILINE)
        if match:
            return match.group(1), match.group(2)
        time.sleep(0.05)
    raise AssertionError(f"No aparecio la region en {path}:\n{path.read_text()}")


def run_case(directory, ports, binary, create_args, attach_args, expected, tag,
             automatic=False):
    count = 1 if automatic else ATTACHERS
    configs = [directory / f"{tag}-a.conf"] + [
        directory / f"{tag}-b{i}.conf" for i in range(count)]
    logs = [directory / f"{tag}-a.log"] + [
        directory / f"{tag}-b{i}.log" for i in range(count)]
    write_config(configs[0], "A", ports[0])
    handles = [path.open("w") for path in logs]
    owner = subprocess.Popen(
        [str(binary), str(configs[0])] + create_args,
        stdout=handles[0], stderr=subprocess.STDOUT, text=True)
    children = []
    try:
        region, owner_id = region_line(logs[0])
        for i in range(count):
            if automatic:
                write_config(configs[i + 1], f"B{i}", ports[i + 1],
                             f"127.0.0.1:{ports[0]}")
                command = [str(binary), str(configs[i + 1]), attach_args[0]] + attach_args[1:]
            else:
                # La primera semilla esta caida: node_addresses debe probar la siguiente.
                addresses = (f"127.0.0.1:1,127.0.0.1:{ports[0]}" if i == 0
                             else f"127.0.0.1:{ports[0]}")
                write_config(configs[i + 1], f"B{i}", ports[i + 1], "", addresses)
                command = [str(binary), str(configs[i + 1]), attach_args[0],
                           region, owner_id] + attach_args[1:]
            children.append(subprocess.Popen(
                command, stdout=handles[i + 1], stderr=subprocess.STDOUT, text=True))
        results = []
        for process in [owner] + children:
            try:
                results.append(process.wait(timeout=25))
            except subprocess.TimeoutExpired:
                process.kill()
                raise AssertionError(f"{tag}: proceso no termino\n" + "\n".join(
                    path.read_text() for path in logs))
        assert results == [0] * len(results), "\n".join(path.read_text() for path in logs)
        owner_text = logs[0].read_text()
        assert f"final total={expected}" in owner_text, owner_text
        for path in logs[1:]:
            text = path.read_text()
            assert f"total={expected}" in text, text
            assert f"wrote={expected}" in text, text
    finally:
        for process in [owner] + children:
            if process.poll() is None:
                process.kill()
        for handle in handles:
            handle.close()


def memory_rows(port):
    """Filas (nombre, paginas, usadas, libres) de la consulta global."""
    status = stress_binary.parent / "dsm_status"
    output = subprocess.run(
        [str(status), "127.0.0.1", str(port), "--global", "--memory", "--pages", "--stats"],
        capture_output=True, text=True, timeout=15)
    assert output.returncode == 0, output.stdout + output.stderr
    rows = re.findall(r"^(\S+) .*?(\d+) +(\d+) +(\d+) *$",
                      output.stdout.split("Memoria por nodo")[1].split("\n\n")[0], re.M)
    return [(name, int(total), int(used), int(free))
            for name, total, used, free in rows if name != "TOTAL"], output.stdout


def run_stress_case(directory, ports):
    """Un nodo con la prueba de estres llena a los demas, que solo aportan memoria."""
    node_binary = stress_binary.parent / "dsm_node"
    peers = len(ports) - 1
    total = 16 * len(ports)
    processes, logs = [], []
    try:
        for i in range(peers):
            conf, log = directory / f"node{i}.conf", directory / f"node{i}.log"
            write_config(conf, f"N{i}", ports[i], f"127.0.0.1:{ports[0]}" if i else "",
                         memory_size="65536")
            logs.append(log)
            with log.open("w") as handle:
                processes.append(subprocess.Popen(
                    [str(node_binary), "--config", str(conf)], stdin=subprocess.DEVNULL,
                    stdout=handle, stderr=subprocess.STDOUT, text=True))
            deadline = time.monotonic() + 10
            while "comandos:" not in log.read_text():
                assert time.monotonic() < deadline, log.read_text()
                time.sleep(0.05)
        conf, log = directory / "stress.conf", directory / "stress.log"
        write_config(conf, "Stress", ports[-1], f"127.0.0.1:{ports[0]}", memory_size="65536")
        with log.open("w") as handle:
            stress = subprocess.Popen(
                [str(stress_binary), str(conf), "--nodes", str(peers + 1)],
                stdin=subprocess.DEVNULL, stdout=handle, stderr=subprocess.STDOUT, text=True)
        processes.append(stress)
        deadline = time.monotonic() + 40
        while "carga activa" not in log.read_text():
            assert stress.poll() is None and time.monotonic() < deadline, log.read_text()
            time.sleep(0.05)
        text = log.read_text()
        assert "RESULT OK" in text and f"nodos_llenos={peers + 1}/{peers + 1}" in text, text
        assert f"paginas={total} bytes={total * 4096}" in text, text
        rows, output = memory_rows(ports[1 % peers])
        assert len(rows) == peers + 1, output
        assert all(row[1:] == (16, 16, 0) for row in rows), output
        assert "stored=si" in output, output
        stress.send_signal(signal.SIGINT)
        assert stress.wait(timeout=30) == 0, log.read_text()
        assert "memoria liberada" in log.read_text(), log.read_text()
        rows, output = memory_rows(ports[0])
        assert len(rows) == peers and all(row[1:] == (16, 0, 16) for row in rows), output
        for process in processes[:-1]:
            process.send_signal(signal.SIGTERM)
        for process, node_log in zip(processes, logs):
            assert process.wait(timeout=10) == 0, node_log.read_text()
    finally:
        for process in processes:
            if process.poll() is None:
                process.kill()


def main():
    hold = str(min(60000, 1000 * (ATTACHERS + 1)))
    with tempfile.TemporaryDirectory() as temporary:
        directory = Path(temporary)
        run_case(directory, free_ports(1 + ATTACHERS), matrix_binary,
                 ["--create", "4", "8", hold], ["--attach", "4", "8"],
                 4 * 8 * (4 * 8 + 1) // 2, "matrix")
        run_case(directory, free_ports(2), matrix_binary,
                 ["--create", "2", "3", hold], ["--auto", "2", "3"],
                 6 * 7 // 2, "matrix-auto", automatic=True)
        if stress_binary is not None:
            run_stress_case(directory, free_ports(6))


if __name__ == "__main__":
    main()
