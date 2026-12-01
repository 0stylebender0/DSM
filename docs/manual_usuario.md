# Manual de usuario

## 1. Propósito y forma de uso

El sistema permite que aplicaciones en distintos procesos compartan regiones lógicas de memoria. Cada región tiene un dueño y un identificador; otros nodos la adjuntan y leen o escriben sus datos. Las páginas se transfieren cuando hacen falta y MSI mantiene la coherencia. Si una aplicación pide más memoria que la de su nodo, el sistema usa la de los demás.

Este manual cubre la instalación, la consola, las cuatro aplicaciones de la API pública y las consultas. La referencia de cada binario está en el [manual de ejecutables](manual_ejecutables.md). Todos los comandos de terminal se escriben en **Bash dentro de Linux**, desde la raíz del repositorio. En Windows, abra Ubuntu en WSL2. Los bloques indicados como comandos de consola se escriben dentro de `dsm_node`, sin anteponer `./build/`.

Cada instancia de `dsm_app`, `dsm_matrix`, `dsm_validate` o `dsm_stress` **ya inicia su propio nodo**. No ejecute además `dsm_node` con la misma configuración: ambos intentarían utilizar el mismo puerto. El cliente `dsm_status` solo consulta y no se incorpora como participante. Con `--auto`, `dsm_app` y `dsm_matrix` se incorporan por `bootstrap_nodes` y descubren la región sin recibir identificadores.

## 2. Instalación y primera comprobación

Necesita Linux x86-64, compilador C++17, Bash, Binutils y Python 3. En Ubuntu/Debian:

```sh
sudo apt update
sudo apt install build-essential python3 git
git clone https://github.com/0stylebender0/ProyectoSO-SistemaDSM.git
cd ProyectoSO-SistemaDSM
bash build_manual.sh
bash test_manual.sh
```

La compilación termina con `Compilacion completada.`. La prueba completa termina con:

```text
PASS: 18 | FAIL: 0 | SKIP: 0 | Total: 18
```

Si ya tiene el repositorio, entre a su carpeta y ejecute los dos scripts; no necesita clonarlo de nuevo. La [guía de compilación](build.md) explica los productos generados y cómo enlazar otra aplicación.

## 3. Preparar configuraciones locales

Para los ejemplos de dos procesos, cree los archivos siguientes una sola vez. A será la semilla en TCP 27400 y B utilizará TCP 27410. Cada uno tiene 16 MiB y heartbeat UDP efímero:

```sh
cat > /tmp/dsm-A.conf <<'EOF'
[general]
node_name=A
memory_size=16777216
page_size=4096
[network]
bind_address=127.0.0.1
tcp_port=27400
heartbeat_port=0
[discovery]
bootstrap_nodes=
node_addresses=
[heartbeat]
interval_ms=1000
timeout_ms=5000
[network_workers]
worker_count=2
max_connections=256
[paging]
request_timeout_ms=5000
EOF

sed -e 's/^node_name=A$/node_name=B/' \
    -e 's/^tcp_port=27400$/tcp_port=27410/' \
    -e 's/^bootstrap_nodes=$/bootstrap_nodes=127.0.0.1:27400/' \
    /tmp/dsm-A.conf > /tmp/dsm-B.conf
```

No cambie el archivo de A mientras su proceso está activo esperando que eso cambie su configuración: se lee al inicializar. Para reiniciar una prueba, cierre ambas aplicaciones y vuelva a iniciarlas.

| Parámetro | Qué controla |
|---|---|
| `node_name` | Nombre legible. La identidad real es el `NodeId`, generado al iniciar. |
| `memory_size` | Memoria máxima que el nodo aporta al cluster, en bytes. La RAM se ocupa al usarla. |
| `page_size` | Página DSM en bytes. Debe ser igual entre participantes, potencia de dos y múltiplo de la página del SO. |
| `window_size` | Espacio virtual para páginas propias y remotas (64 GiB por defecto). No consume RAM. |
| `bind_address` | Dirección local de escucha y dirección anunciada. Use `127.0.0.1` para localhost y la IPv4 real para máquinas distintas. |
| `tcp_port` | Descubrimiento, transferencia, coherencia y consultas. Debe estar libre por instancia. |
| `heartbeat_port` | Puerto UDP. Cero solicita uno efímero; para máquinas distintas conviene fijarlo y abrirlo en el firewall. |
| `bootstrap_nodes` | Semilla `host:puerto_TCP`; vacío en el primer nodo. |
| `node_addresses` | Otras semillas, separadas por coma; se prueban al incorporarse si una dirección falla. |
| `interval_ms`, `timeout_ms` | Intervalo del heartbeat y umbral de sospecha. `UNAVAILABLE` llega tras timeout más un intervalo. |
| `worker_count`, `max_connections` | Hilos de red por grupo y límite de conexiones. |
| `request_timeout_ms` | Plazo de solicitudes internas de páginas y control. No aumenta la duración de las aplicaciones. |
| `remote_cache_pages` | Copias remotas que el nodo conserva. Cero: tantas como páginas aporta. Mínimo efectivo 16. |

La configuración distribuida `config/dsm.conf` usa 100 MiB, TCP 27400 y UDP efímero. No fija `node_name`: use `--name` o agregue la clave. Su `bind_address=127.0.0.1` solo admite procesos de esta máquina: para varias máquinas use la plantilla remota.

## 4. Consola administrativa

Abra dos terminales en la carpeta del proyecto. En la primera:

```sh
./build/dsm_node --config /tmp/dsm-A.conf
```

En la segunda:

```sh
./build/dsm_node --config /tmp/dsm-B.conf
```

`--name`, `--tcp-port` y `--bootstrap` reemplazan los valores del archivo; `--demo-app` ejecuta la aplicación interna.

Cuando aparezca la lista de comandos, escriba dentro de cualquiera de las consolas:

```text
nodes
nodes --active
memory
memory --global
pages
pages --global
stats
stats --global
history
info
```

| Comando | Interpretación |
|---|---|
| `nodes` | Participantes conocidos, dirección, estado y tiempo desde el último contacto. |
| `nodes --active` | Excluye los `UNAVAILABLE`; incluye los `SUSPECT`. |
| `memory` / `memory --global` | Capacidad configurada y reservada; páginas que el nodo aporta, usadas y libres. Las copias de otros nodos no cuentan. |
| `pages` / `pages --global` | Estado I, S o M de cada página, dueño, proceso (`pid`) y nodo que la pidió, orden y si el dueño guarda el dato. |
| `stats` / `stats --global` | Fallos, transferencias, tráfico e invalidaciones. |
| `history` | Incorporaciones, salidas y cambios de disponibilidad registrados localmente. |
| `info` | Configuración, identidad, puertos y resumen local. |
| `quit` | Cierre ordenado de esa consola. |

Iniciar la consola sin `--demo-app` no crea datos por sí solo: es normal que `pages` esté vacío hasta que otro nodo use su memoria. Para un ejercicio automático con datos y secuencia de incorporación A, B, C, A, cierre estas consolas y ejecute:

```sh
bash scripts/demo_local.sh
```

Esta demo utiliza la aplicación interna del nodo; las aplicaciones de las secciones siguientes usan la API pública.

## 5. Compartir un número entre dos aplicaciones

Cierre las consolas anteriores para liberar sus puertos. En la terminal A:

```sh
./build/dsm_app /tmp/dsm-A.conf
```

A crea una página, escribe **42** y muestra `Nodo:` y `Region:`. Mantenga esa terminal abierta sin presionar Enter. En B sustituya `REGION_ID` y `OWNER_ID` por esos números, respectivamente:

```sh
./build/dsm_app /tmp/dsm-B.conf REGION_ID OWNER_ID
```

B debe imprimir:

```text
Valor remoto: 42
Nuevo valor: 43
```

Cuando B termine, vuelva a A y presione Enter. A debe imprimir `Valor final: 43`, liberar la región y cerrar. Después de cada ejecución puede comprobar `echo $?`; cero indica éxito. Los identificadores cambian al repetir la prueba: no reutilice los de una ejecución anterior.

### Adjuntar sin identificadores (`--auto`)

`dsm_app` y `dsm_matrix` aceptan `--auto` en lugar de la pareja `region_id owner_id`. La app se incorpora con el `bootstrap_nodes` de su propia configuración, consulta las regiones de cada participante conocido y adjunta la más pequeña que quepa en lo que necesita; si hay empate, elige la de menor `region_id`. Espera hasta cinco segundos a que aparezca una región.

```sh
./build/dsm_app /tmp/dsm-B.conf --auto
./build/dsm_matrix /tmp/dsm-B.conf --auto 4 4
```

El dueño debe mantener la región viva mientras la otra app adjunta. Si hay varias regiones compatibles, `--auto` elige por tamaño: use `--attach` con identificadores explícitos cuando la distinción importe. Un `dsm_node` iniciado sin `--demo-app` no crea regiones, así que no ofrece nada que descubrir; la memoria que presta a otros nodos tampoco aparece.

`--auto` y `--attach` requieren una región que quepa completa en el nodo que la creó: una región repartida no se adjunta con una sola llamada.

## 6. Matriz con suma por fila y total remoto

En A:

```sh
./build/dsm_matrix /tmp/dsm-A.conf --create 4 4 60000
```

La matriz contiene 1 a 16 en orden por filas. Mantenga A activo y ejecute en B con los identificadores recién impresos:

```sh
./build/dsm_matrix /tmp/dsm-B.conf --attach REGION_ID OWNER_ID 4 4
```

Las sumas esperadas son:

| Fila, desde cero | Valores | Suma |
|---:|---|---:|
| 0 | 1, 2, 3, 4 | 10 |
| 1 | 5, 6, 7, 8 | 26 |
| 2 | 9, 10, 11, 12 | 42 |
| 3 | 13, 14, 15, 16 | 58 |
| Total | 1 a 16 | 136 |

B escribe **136** en una casilla adicional después de la matriz. A debe terminar con `[matrix] final total=136`. La matriz se almacena como una secuencia de enteros de 64 bits; B debe usar las mismas dimensiones que A.

### Tiempo disponible para conectar otro proceso

`dsm_matrix` acepta como máximo **60000 ms** en el argumento opcional `hold-ms`. Un valor como `300000` produce `hold-ms demasiado grande`. `request_timeout_ms` del `.conf` no modifica este límite. Prepare la terminal B y use 60000; vuelva a crear la región si se vence el tiempo. Para una práctica sin límite de espera por Enter, use `dsm_app`; para una validación de hasta diez minutos, `dsm_validate` admite `--hold-ms 600000`.

## 7. Validación con varias páginas e hilos

Una comprobación local de cuatro páginas, dos hilos y una región:

```sh
./build/dsm_validate /tmp/dsm-A.conf --pages 4 --threads 2 --regions 1 --seed 424242
```

La aplicación escribe un patrón determinista, verifica sus bytes, calcula checksums y muestra las páginas verificadas. El éxito se indica con `[validate] RESULT OK` y código 0. Para comparar la misma región entre nodos, todos deben utilizar la misma semilla. Los checksums de regiones distintas no tienen por qué coincidir, porque el patrón incluye el identificador de región.

Para la validación final reproducible de cuatro nodos:

```sh
bash scripts/demo_final.sh
echo $?
```

La demo realiza tres fases:

1. A, B y C crean una región cada uno, con cuatro páginas y dos hilos. D observa. Compara 12 observaciones de checksum: cada región se ve desde cuatro nodos.
2. Mata a D con `SIGKILL`, comprueba su detección y muestra una consulta global parcial con tres respuestas de cuatro nodos conocidos.
3. Inicia D2 con identidad nueva, verifica las tres regiones y espera el cierre de los dueños.

La última salida debe incluir `Demo final completada` y `Checksums: 3 regiones, todos coincidentes.`. El código debe ser 0. D cae como observador para conservar los datos de los dueños. Esta prueba verifica reincorporación, no recuperación del contenido de un dueño perdido.

Por defecto utiliza TCP 28400, 28410, 28420 y 28430, y los UDP consecutivos. Si están ocupados, cierre la ejecución anterior o elija otra base que deje esos puertos libres:

```sh
bash scripts/demo_final.sh 29400
```

El script elimina sus archivos temporales al terminar. Para conservar la salida en otro lugar:

```sh
set -o pipefail
bash scripts/demo_final.sh 29400 2>&1 | tee /tmp/demo-final.log
```

### Prueba de estrés del cluster (`dsm_stress`)

Un nodo reserva toda la memoria libre del cluster, la escribe y la verifica; los
demás son `dsm_node` normales que solo aportan `memory_size`. Funciona con
cualquier cantidad de nodos y de memoria.

En localhost, cinco nodos en cinco terminales (cambie nombre y puerto):

```sh
./build/dsm_node --config config/dsm.conf --name N1 --tcp-port 27400
./build/dsm_node --config config/dsm.conf --name N2 --tcp-port 27410 --bootstrap 127.0.0.1:27400
./build/dsm_node --config config/dsm.conf --name N3 --tcp-port 27420 --bootstrap 127.0.0.1:27400
./build/dsm_node --config config/dsm.conf --name N4 --tcp-port 27430 --bootstrap 127.0.0.1:27400
./build/dsm_node --config config/dsm.conf --name N5 --tcp-port 27440 --bootstrap 127.0.0.1:27400
```

En la sexta terminal, la prueba, que es el sexto nodo:

```sh
sed -E -e 's/^tcp_port=.*/tcp_port=27450/' \
       -e 's/^bootstrap_nodes=.*/bootstrap_nodes=127.0.0.1:27400/' \
       config/dsm.conf > /tmp/dsm-S.conf
echo 'node_name=S' >> /tmp/dsm-S.conf
./build/dsm_stress /tmp/dsm-S.conf --nodes 6
```

En varias máquinas, cada nodo usa su IPv4 en `bind_address` y
`bootstrap_nodes=<IP del primero>:27400`; puede usarse el mismo puerto en todas.
La guía está en [remote.md](remote.md#9-prueba-de-estrés-en-varias-máquinas).

Antes de usar los 100 MiB de `config/dsm.conf`, pruebe con menos: copie el archivo
con `memory_size=4194304` (4 MiB) y úselo en todos los nodos. En localhost las
memorias de todos los nodos se suman en la misma RAM, y los dueños pueden ocupar
hasta el doble de su `memory_size` (contenido de respaldo y copia local).

Salida esperada (ejemplo real con dos nodos de 16 páginas):

```text
[stress] reservadas 32 paginas
[stress] escritura: 32/32 paginas en 0.00 s (61.89 MB/s)
[stress] verificacion: 32/32 paginas en 0.00 s (125.00 MB/s)
...
Nodo     Capacidad      Usadas        %
N1              16          16   100.0%
N2 *            16          16   100.0%
TOTAL           32          32

[stress] RESULT OK nodos_llenos=2/2
```

Cuando aparezca `carga activa`, consulte desde cualquier nodo:

| Comando | Qué debe verse |
|---|---|
| `memory --global` | `Usadas` = `Paginas` y `Libres` = 0 en todos |
| `stats --global` | Páginas propias por nodo; fallos, transferencias y bytes |
| `pages --global` | Por página: dueño, `pid`, `node`, `order`, `stored` (listado largo) |

Desde fuera: `./build/dsm_status 127.0.0.1 27400 --global --memory --stats`.

`Usadas` indica páginas asignadas. `stored=si` indica que el dueño guarda además el
dato. Si las páginas remotas caben en la caché (por ejemplo, dos nodos iguales), no
hay desalojo y pueden aparecer con `stored=no`: el dato está en el nodo de estrés.
Para forzar el traslado, baje `remote_cache_pages` (mínimo 16) en el nodo de estrés.

Enter o Ctrl+C liberan todo; `memory --global` debe volver a `Usadas` = 0.
Opciones: `--threads` (4), `--rounds` (2) y `--hold-ms` para terminar sin
intervención (hasta 86400000 ms). El resultado es `RESULT OK nodos_llenos=6/6` y código de salida 0.

## 8. Consultar un proceso en ejecución

Mientras A esté activo, abra otra terminal:

```sh
./build/dsm_status 127.0.0.1 27400 --nodes
./build/dsm_status 127.0.0.1 27400 --memory --pages --stats
./build/dsm_status 127.0.0.1 27400 --global
./build/dsm_status 127.0.0.1 27400 --global --all
```

El primer comando solo consulta la lista conocida. `--global` descubre participantes con `NODE_LIST_REQUEST` y consulta a cada uno con `STATUS_REQUEST`. Sin secciones explícitas muestra memoria, páginas y estadísticas; `--all` añade historial y nodos. `--global --nodes` sirve para comprobar participantes que respondieron, sin agregar los contadores de memoria o páginas.

| Salida | Significado |
|---|---|
| `global_partial=no` | Respondieron correctamente todos los participantes descubiertos. |
| `global_partial=si` | Falta al menos una respuesta o alguna fue inválida. |
| `global_nodes_known` | Participantes descubiertos en la consulta. |
| `global_nodes_responded` | Respuestas válidas utilizadas. |
| `global_nodes_unavailable` | Participantes no consultados correctamente; no equivale necesariamente a caídas confirmadas por heartbeat. |
| `NO CONSULTADO` | La fila se conserva con la causa y se excluye de los totales. |
| `total_*` | Suma de los valores locales de quienes respondieron. |

El código de salida de `dsm_status` es **0** para una consulta completa, **2** para una global parcial y **1** para errores de argumentos, descubrimiento o consulta inicial. Un código 2 no invalida las respuestas disponibles.

`memory_reserved` es el aporte redondeado a páginas; `memory_pages_used` cuenta las páginas que el nodo aporta como dueño, a procesos propios o de otros nodos, aunque no se hayan escrito. Las copias adjuntas no cuentan. Los totales de páginas cuentan copias locales: una página lógica compartida por tres nodos puede aparecer tres veces. No son métricas de consumo físico único ni snapshots simultáneos de todo el cluster.

### Exportar un informe HTML

Ejecute el binario por su ruta absoluta desde una carpeta de evidencias fuera del repositorio:

```sh
DSM_STATUS_BIN="$PWD/build/dsm_status"
mkdir -p /tmp/dsm-informes
cd /tmp/dsm-informes
"$DSM_STATUS_BIN" 127.0.0.1 27400 --global --all --html
```

Se genera `dsm-global-127.0.0.1-27400.html`. Ábralo con un navegador; `--open` solicita abrirlo con `xdg-open` si hay escritorio disponible. El mismo nombre se sobrescribe al repetir la consulta: renómbrelo si necesita conservar varias mediciones. Regrese a la carpeta del proyecto antes de continuar con comandos relativos.

## 9. Uso en dos o más computadoras

Compile la misma revisión en cada equipo y use la IPv4 que los otros puedan alcanzar. Cada participante necesita un puerto TCP y otro UDP de entrada. No utilice `127.0.0.1` ni `0.0.0.0` como dirección anunciada para un despliegue remoto.

La [guía multimáquina](remote.md) contiene los comandos para dos, tres y cuatro equipos, apertura de puertos, plantilla y comprobaciones. En WSL2, compruebe también el recorrido de red desde la otra computadora y las reglas de Windows; un acceso exitoso desde el propio host no demuestra conectividad bidireccional entre participantes.

## 10. Cierre y solución de problemas

En consola use `quit`; en `dsm_app`, termine B y después presione Enter en A. La matriz y la validación concluyen automáticamente tras su espera; `dsm_stress`, con Enter o Ctrl+C. Cierre antes las aplicaciones que los nodos que les prestan memoria. No mate al dueño mientras otro nodo necesita devolverle páginas. `SIGKILL` se reserva para la prueba de caída y no constituye una salida limpia.

| Problema | Acción |
|---|---|
| `No such file or directory` al ejecutar un binario | Entre a la raíz y compile con `bash build_manual.sh`. |
| Error de `bind` o puerto ocupado | Cierre la instancia anterior o cambie el TCP y el UDP fijo de esa instancia. |
| B no encuentra la región | Confirme que A siga activo, que B se incorporó y que utiliza los IDs de la ejecución actual. |
| Error de página o tamaño incompatible | Iguale `page_size` en todos los nodos y use una configuración válida para el SO. |
| `hold-ms demasiado grande` | En la matriz el máximo es 60000; prepare B antes de iniciar A. |
| Suma remota correcta pero resultado final de A en cero | B terminó tarde o no escribió la casilla final; repita dentro del tiempo de A. |
| Nodo marcado caído aunque siga abierto | Revise UDP, dirección anunciada y `heartbeat_port`; un proceso pausado también deja de enviar heartbeat. |
| Consulta global parcial | Lea la fila `NO CONSULTADO`; compruebe proceso, TCP, UDP y tiempo de espera. |
| `OUT_OF_MEMORY` o `memoria insuficiente en el cluster` | Revise `memory --global`: no hay páginas libres suficientes o algún nodo está `UNAVAILABLE`. |
| `Usadas` no vuelve a cero tras un `kill -9` | La memoria prestada se recupera cuando otro nodo la pide y el anterior figura como caído. Reiniciar el nodo también la libera. |
| `dsm_stress`: `no aparecieron N nodos` | Inicie los nodos antes; espera hasta 60 s. `--nodes` cuenta también al de estrés. |
| `mmap fallo` o `memfd fallo` al iniciar | Reduzca `window_size` (límite de espacio virtual, `ulimit -v`). |
| Error de protocolo o versión | Recompile todos los nodos con la misma revisión (protocolo 8). |
| `shutdown` devuelve error de red | Termine consumidores antes del dueño y revise conectividad. En aplicaciones propias, conserve el runtime para reintentar el cierre. |

El sistema no conserva datos tras terminar los procesos y no recupera una región, ni los tramos prestados, si desaparece su dueño. Su API no proporciona permisos de solo lectura, transacciones ni sincronización distribuida de operaciones compuestas. Para desarrollar otra aplicación consulte el [manual de API](api.md).
