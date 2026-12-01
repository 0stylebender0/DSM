# Manual de los ejecutables de `build/`

Cómo usar cada programa generado por `./build_manual.sh`. Todos los comandos se
escriben en Bash, desde la raíz del repositorio.

| Ejecutable | Para qué sirve | ¿Inicia un nodo? |
|---|---|---|
| [`dsm_node`](#2-dsm_node-nodo-con-consola) | Nodo que aporta memoria, con consola de consultas | Sí |
| [`dsm_status`](#3-dsm_status-consultas-desde-fuera) | Consultar un nodo o todo el cluster; exportar HTML | No |
| [`dsm_app`](#4-dsm_app-un-número-compartido) | Ejemplo mínimo: compartir un número | Sí |
| [`dsm_matrix`](#5-dsm_matrix-matriz-compartida) | Matriz compartida con sumas por fila | Sí |
| [`dsm_validate`](#6-dsm_validate-validación-con-checksums) | Validar datos entre nodos con checksums | Sí |
| [`dsm_stress`](#7-dsm_stress-llenar-el-cluster) | Llenar la memoria de todo el cluster | Sí |
| [`test_*`](#8-pruebas-test_) | Pruebas automáticas | Temporales |

`libdsm.a` y `manual_obj/` no se ejecutan: son la biblioteca y los objetos para
enlazar aplicaciones propias ([API](api.md)).

**Cada programa que inicia un nodo necesita su propio archivo y su propio puerto
TCP.** No ejecute `dsm_node` y una aplicación con la misma configuración a la vez.

## 1. Antes de empezar

Compile:

```sh
./build_manual.sh
```

Cree tres configuraciones para los ejemplos. A es el primer nodo; B

```sh
sed \
  -e 's|@NODE_NAME@|NODO_X|g' \                     # Nombre del nodo
  -e 's|@BIND_ADDRESS@|<IP-NODO_X>|g' \             # Ip del dispositivo actual
  -e 's|@TCP_PORT@|27400|g' \                       # Puerto del nodo, si es en una maquina local no se pueden repetir puertos
  -e 's|@HEARTBEAT_PORT@|27401|g' \
  -e 's|@BOOTSTRAP_NODES@|IP:Puerto|g' \                # Nodo semilla para incorporarse al sistema (dejar || vacio si se va a crear el semilla)
  -e 's|@NODE_ADDRESSES@||g' \                          # Mas nodos (se puede omitir)
  config/remote-node.conf.template > /tmp/NODO_X.conf   # Ruta donde se guarda la configuracion

```

Cada nodo aporta 4 MiB (1024 páginas). Para varias computadoras use la IPv4 real en
`bind_address` y en la semilla: vea [remote.md](remote.md). Todos los parámetros se
explican en el [manual de usuario](manual_usuario.md#3-preparar-configuraciones-locales).

Inicie siempre primero el nodo semilla (A). El código de salida (`echo $?`) es 0 si
todo salió bien.

## 2. `dsm_node`: nodo con consola

Aporta su memoria al cluster y permite consultarlo.

```sh
./build/dsm_node --config /tmp/dsm-A.conf     # terminal 1
./build/dsm_node --config /tmp/dsm-B.conf     # terminal 2
```

| Opción | Efecto |
|---|---|
| `--config <ruta>` | Archivo de configuración (por defecto `config/dsm.conf`) |
| `--name <nombre>` | Reemplaza `node_name` |
| `--tcp-port <puerto>` | Reemplaza `tcp_port` |
| `--bootstrap <host:puerto>` | Reemplaza `bootstrap_nodes` |
| `--demo-app` | Ejecuta la demo interna (crea y verifica una página) |
| `--app <nombre>` | Igual que `--demo-app`, con otro nombre en la salida |
| `--help` | Ayuda |

Comandos dentro de la consola:

| Comando | Muestra |
|---|---|
| `nodes` | Nodos conocidos y su estado |
| `nodes --active` | Solo los que no están caídos |
| `memory` | Memoria de este nodo: páginas usadas y libres |
| `pages` | Tabla de páginas: estado MSI, dueño, proceso, orden |
| `stats` | Fallos, transferencias, bytes, invalidaciones |
| `memory --global`, `pages --global`, `stats --global` | Lo mismo, de todo el cluster |
| `history` | Entradas y cambios de estado de los nodos |
| `info` | Configuración y resumen del nodo |
| `quit` | Cierra el nodo (también Ctrl+C) |

Ejemplo de `nodes`:

```text
[A] nodos conocidos: 1
                  ID  Nombre  Direccion        Estado  Ultimo  Memoria
17735131918294218494  A       127.0.0.1:29700  ACTIVE  local   4194304 bytes / 4 MB
```

Un nodo sin actividad tiene `pages` vacío: se llena cuando otro usa su memoria.

## 3. `dsm_status`: consultas desde fuera

Consulta un nodo que ya está corriendo (cualquiera de los programas que inician
uno), sin unirse al cluster.

```sh
./build/dsm_status <IPv4> <puerto> [opciones]
```

| Opción | Muestra |
|---|---|
| (ninguna) | Identidad del nodo |
| `--nodes` | Participantes conocidos |
| `--memory` | Memoria |
| `--pages` | Tabla de páginas |
| `--stats` | Estadísticas |
| `--history` | Historial |
| `--all` | Todo lo anterior |
| `--global` | Consulta a todos los nodos; sin más opciones: memoria, páginas y estadísticas |
| `--html` | Guarda el resultado en un `.html` en la carpeta actual |
| `--open` | Guarda el HTML y lo abre en el navegador |

```sh
./build/dsm_status 127.0.0.1 27400 --nodes
./build/dsm_status 127.0.0.1 27400 --global --memory --stats
./build/dsm_status 127.0.0.1 27400 --global --all --open
```

Ejemplo de `--global --memory` (dos nodos llenos de 16 páginas):

```text
Memoria por nodo
Nombre  Configurada  Reservada  Paginas  Usadas  Libres
N1            64 KB      64 KB       16      16       0
N2            64 KB      64 KB       16      16       0
TOTAL        128 KB     128 KB       32      32       0
```

| Código | Significado |
|---:|---|
| 0 | Consulta completa |
| 1 | No se pudo consultar (por ejemplo, `Error conectando: Connection refused`) |
| 2 | Global parcial: algún nodo no respondió (aparece `NO CONSULTADO`) |

## 4. `dsm_app`: un número compartido

Un proceso crea una página con el valor 42; otro la lee y escribe 43.

```sh
./build/dsm_app <config>                          # crea
./build/dsm_app <config> --auto                   # adjunta, buscando la región
./build/dsm_app <config> <region_id> <owner_id>   # adjunta esa región
```

1. Terminal 1: `./build/dsm_app /tmp/dsm-A.conf`. **No presione Enter todavía.**

   ```text
   Nodo: 13797136067241938758
   Region: 8698813245164428438
   Valor inicial: 42
   Puedes adjuntar esta region desde otra app. Enter para terminar.
   ```

2. Terminal 2: `./build/dsm_app /tmp/dsm-B.conf --auto`

   ```text
   Valor remoto: 42
   Nuevo valor: 43
   ```

3. Terminal 1: Enter. Debe mostrar `Valor final: 43`.

Con identificadores, `<region_id>` es el número de `Region:` y `<owner_id>` el de
`Nodo:`. Cambian en cada ejecución.

## 5. `dsm_matrix`: matriz compartida

El creador llena la matriz con 1, 2, 3… y el otro proceso suma cada fila y escribe
el total de vuelta.

```sh
./build/dsm_matrix <config> --create <filas> <columnas> [hold-ms]
./build/dsm_matrix <config> --auto <filas> <columnas>
./build/dsm_matrix <config> --attach <region_id> <owner_id> <filas> <columnas>
```

`hold-ms` es cuánto espera el creador, en milisegundos: máximo 60000. Sin él, termina
de inmediato y nadie alcanza a adjuntar.

1. Terminal 1: `./build/dsm_matrix /tmp/dsm-A.conf --create 4 4 60000`
2. Terminal 2, antes de un minuto: `./build/dsm_matrix /tmp/dsm-B.conf --auto 4 4`

   ```text
   [matrix] fila=0 suma=10
   [matrix] fila=1 suma=26
   [matrix] fila=2 suma=42
   [matrix] fila=3 suma=58
   [matrix] region=3373374329643554735 filas=4 columnas=4 total=136 wrote=136
   [matrix] faults=2 transfers=2
   ```

3. Al vencer la espera, la terminal 1 muestra `[matrix] final total=136`. Si muestra
   0, el otro proceso no llegó a escribir.

Use las mismas dimensiones en ambos. Para `--attach`, tome `region=` y `owner=` de la
terminal 1. La matriz debe caber en la memoria del nodo que la crea: si se reparte
entre varios, otro proceso no puede adjuntarla completa.

## 6. `dsm_validate`: validación con checksums

Escribe un patrón conocido con varios hilos, lo verifica byte a byte y compara las
regiones de los demás nodos.

```sh
./build/dsm_validate <config> [opciones]
```

| Opción | Efecto | Default |
|---|---|---:|
| `--pages <n>` | Páginas por región (1 a 1024) | 4 |
| `--threads <n>` | Hilos (1 a 64) | 2 |
| `--regions <n>` | Regiones propias (0 a 64); 0 solo verifica a los demás | 1 |
| `--expect-nodes <n>` | Nodos totales que deben estar | 1 |
| `--expect-peers <n>` | Otros nodos cuyas regiones se verifican | 0 |
| `--membership-timeout-ms <n>` | Espera máxima por los nodos (hasta 600000) | 15000 |
| `--verify-timeout-ms <n>` | Espera máxima de verificación (hasta 600000) | 20000 |
| `--hold-ms <n>` | Tiempo activo después del éxito (hasta 600000) | 0 |
| `--seed <n>` | Semilla del patrón; **igual en todos los nodos** | 20261126 |

Un solo nodo:

```sh
./build/dsm_validate /tmp/dsm-A.conf
```

```text
[checksum] source=local region=2612324085810539695 owner=... pages=4 bytes=16384 value=0x80e75495f0ca4fbd
[validate] local regions=1 pages=4 bytes=16384
[validate] remote peers=0 regions=0 bytes=0
[validate] RESULT OK
```

Tres nodos, uno por terminal, empezando por A:

```sh
./build/dsm_validate /tmp/dsm-A.conf --expect-nodes 3 --expect-peers 2 --hold-ms 30000
./build/dsm_validate /tmp/dsm-B.conf --expect-nodes 3 --expect-peers 2 --hold-ms 30000
./build/dsm_validate /tmp/dsm-C.conf --expect-nodes 3 --expect-peers 2 --hold-ms 30000
```

Inícielos dentro de los 15 segundos. Los tres deben terminar en `RESULT OK`, y el
`value=` de una misma `region=` debe ser igual en todos. Las regiones propias deben
caber en el nodo: con 4 MiB, `--pages` × `--regions` no debe pasar de 1024.

## 7. `dsm_stress`: llenar el cluster

Desde un solo nodo reserva toda la memoria libre del cluster, la escribe, la verifica
y la mantiene ocupada para que pueda consultarla.

```sh
./build/dsm_stress <config> [--nodes N] [--threads T] [--rounds R] [--hold-ms MS]
```

| Opción | Efecto | Default |
|---|---|---:|
| `--nodes N` | Nodos que deben estar, **contando este**; espera hasta 60 s | No verifica; espera 2 s |
| `--threads T` | Hilos (1 a 64) | 4 |
| `--rounds R` | Rondas de incremento y verificación | 2 |
| `--hold-ms MS` | Mantener la carga ese tiempo (hasta 86400000) | Hasta Enter o Ctrl+C |

1. Terminal 1: `./build/dsm_node --config /tmp/dsm-A.conf`
2. Terminal 2: `./build/dsm_node --config /tmp/dsm-B.conf`
3. Terminal 3: `./build/dsm_stress /tmp/dsm-C.conf --nodes 3`

   Al final aparece la tabla por nodo y:

   ```text
   [stress] RESULT OK nodos_llenos=3/3
   [stress] carga activa; Enter o Ctrl+C para liberar
   ```

4. En la consola de A o B: `memory --global`. Todos deben tener `Libres` en 0.
5. Terminal 3: Enter. `memory --global` debe volver a `Usadas` en 0.

Para más nodos, agregue otros `dsm_node` con distinto nombre y puerto, y aumente
`--nodes`. `nodos_llenos` solo cuenta lo que ocupó esta prueba.

`Usadas` indica páginas asignadas. Para saber si el dato reside además en el nodo
dueño, vea `stored=si` en `pages --global`. Con pocos nodos, las páginas remotas
pueden caber en la caché del nodo de estrés y aparecer `stored=no`; para forzar el
traslado, baje `remote_cache_pages` (mínimo 16) en su configuración.

No cierre los otros nodos antes que el de estrés: se pierde lo que guardaban.

## 8. Pruebas `test_*`

Lo más simple es ejecutarlas todas, incluidas las de Python:

```sh
./test_manual.sh     # PASS: 18 | FAIL: 0 | SKIP: 0 | Total: 18
```

Una sola: `./build/test_msi; echo $?`. No reciben argumentos, salvo `test_api`, que
recibe la ruta de `dsm_app`: `./build/test_api ./build/dsm_app`.

| Prueba | Qué comprueba |
|---|---|
| `test_api` | API pública |
| `test_concurrency` | Hilos y accesos simultáneos |
| `test_fault` | Manejo de SIGSEGV |
| `test_global` | Consultas globales |
| `test_heartbeat` | Detección de nodos caídos |
| `test_membership` | Entrada y salida de nodos |
| `test_msi` | Coherencia MSI |
| `test_network` | Servidor TCP |
| `test_page_transfer` | Transferencia de páginas |
| `test_pager` | Tabla de páginas y permisos |
| `test_protocol` | Formato de los mensajes |
| `test_release` | Liberación de regiones |
| `test_remote_alloc` | Memoria de otros nodos |
| `test_recovery` | Caídas de lectores, escritores y dueños; cupo de conexiones |

`test_fault` puede mostrar errores provocados a propósito: lo que importa es el código
de salida.

## 9. Problemas comunes

| Mensaje o situación | Qué hacer |
|---|---|
| `no se pudo iniciar la escucha TCP` | El puerto está ocupado: cierre el otro programa o cambie `tcp_port` |
| `Error conectando: Connection refused` | No hay un nodo en esa IP y puerto |
| `DSM: conexion fallo: Connection refused`, o el nodo no se une | Inicie primero la semilla y revise `bootstrap_nodes` |
| `no hay regiones remotas donde adjuntar` | El creador terminó o no ha empezado; `--auto` espera solo 5 s |
| `hold-ms demasiado grande` | En `dsm_matrix` el máximo es 60000 |
| `no aparecieron N nodos` | Faltan nodos, o `--nodes` no cuenta el de estrés |
| `no habia memoria libre` | Otro proceso ocupa el cluster: revise `memory --global` |
| Tras un `kill -9`, `Usadas` no baja | Se recupera cuando otro nodo pide esa memoria, o al reiniciar el nodo |
