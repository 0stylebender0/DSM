# Instituto Tecnológico de Costa Rica

**Escuela de Ingeniería en Computación, Cartago**

**IC-6600 – Principios de Sistemas Operativos**

**II Semestre 2026**

**Profesor:** M.Sc. Esteban Arias Méndez

**Integrantes:** Daniel Campos, Isaac Gamboa

# Entregable 1 – Documento de Diseño

## Implementación de un Sistema de Memoria Compartida Distribuida (DSM) con Paginación bajo Demanda y Coherencia MSI

**Lenguaje de implementación:** C++
**Sistema operativo:** Linux

---

> Las secciones 1 a 16 conservan la estructura del Entregable 1, con estructuras,
> mensajes y parámetros actualizados según el código. Las secciones 18 a 20
> describen lo implementado después.

# 1. Alcance del sistema

La primera versión del sistema estará enfocada en proporcionar las siguientes funcionalidades:

1. Inicio de un nodo DSM mediante un archivo de configuración.
2. Incorporación dinámica de nuevos nodos a un sistema existente.
3. Descubrimiento y registro de nodos participantes.
4. Reserva y administración de memoria local.
5. Administración de un espacio de direcciones DSM lógico.
6. Asignación de páginas a nodos propietarios.
7. Carga de páginas bajo demanda.
8. Sincronización de páginas mediante el protocolo MSI.
9. Comunicación concurrente entre nodos.
10. Consultas de información local y global.
11. Ejecución de aplicaciones de prueba mediante un API de memoria compartida.
12. Asignación de memoria de otros nodos cuando no alcanza la local (sección 20).

La arquitectura inicial no contempla un mecanismo completo de recuperación de datos ante la pérdida permanente de un nodo. La redundancia y tolerancia a fallos se consideran una posible extensión del sistema.

---

# 2. Supuestos y decisiones de diseño

Para establecer una base común de implementación, se definen los siguientes supuestos:

| Característica | Decisión |
|---|---|
| Lenguaje | C++ |
| Plataforma | Linux |
| Arquitectura | Peer-to-peer |
| Cantidad de nodos | Dinámica, sin cantidad fija definida en código |
| Comunicación de datos | TCP |
| Comunicación de heartbeat | UDP |
| Tamaño de página predeterminado | 4096 bytes |
| Tamaño de página | Configurable |
| Reserva de memoria | `mmap` |
| Protección de páginas | `mprotect` |
| Detección de fallos | `sigaction` y `SIGSEGV` |
| Concurrencia | Pthreads |
| Sincronización | Mutexes y semáforos POSIX |
| Coherencia | MSI |
| Configuración | Archivo `.conf` |
| Aplicaciones | Consumirán el API del DSM |

### 2.1 Arquitectura descentralizada

Todos los nodos tendrán las mismas responsabilidades fundamentales. No existirá un nodo maestro ni un servidor central encargado de administrar las páginas.

Cada nodo podrá:

- Incorporarse a un sistema DSM existente.
- Registrar su información y compartir su capacidad de memoria.
- Solicitar páginas almacenadas en otros nodos.
- Proporcionar páginas a otros participantes.
- Administrar las páginas que tenga asignadas.
- Mantener copias locales de páginas compartidas.
- Participar en los mecanismos de coherencia.
- Consultar información global del sistema.

La información de los participantes será replicada entre los nodos mediante mensajes de control.

### 2.2 Incorporación dinámica

La cantidad de nodos no estará definida previamente en el código ni limitada por una lista fija en el archivo de configuración.

Se utilizará un mecanismo de descubrimiento mediante nodos semilla (*bootstrap*).

El primer nodo podrá iniciar un nuevo sistema DSM. Los nodos posteriores podrán conectarse indicando la dirección IP y el puerto de cualquier participante conocido.

Por ejemplo:

```bash
./dsm_node --config dsm.conf --bootstrap 192.168.1.10:5000
```

Cuando un nodo se incorpore:

1. Establecerá una conexión TCP con un nodo existente.
2. Enviará un mensaje `JOIN_REQUEST`.
3. Recibirá la información de los nodos conocidos.
4. El nodo semilla anunciará la incorporación al resto de participantes.
5. Registrará la información de los nodos recibidos.
6. Comenzará a participar en el intercambio de páginas y mensajes de heartbeat.

El nodo utilizado para el descubrimiento inicial no tendrá responsabilidades especiales después de completar el proceso de incorporación.

---

# 3. Arquitectura general del sistema

## 3.1 Descripción general

El sistema estará compuesto por múltiples instancias independientes del programa DSM, cada una ejecutándose en una computadora o terminal diferente.

Cada instancia representará un nodo del sistema y tendrá los módulos necesarios para administrar su memoria, comunicarse con otros participantes y atender las solicitudes de los procesos locales.

La arquitectura estará dividida en cinco componentes principales:

1. Virtual Memory Manager.
2. Network Manager.
3. Pager.
4. Data Structures and Tables.
5. DSM API.

### 3.2 Virtual Memory Manager

Este módulo será responsable de administrar el espacio de memoria virtual reservado por el nodo.

Sus principales responsabilidades serán:

- Reservar el espacio de direcciones mediante `mmap`.
- Establecer los permisos de acceso mediante `mprotect`.
- Administrar las regiones de memoria utilizadas por el DSM.
- Habilitar los permisos correspondientes cuando una página esté disponible localmente.
- Mantener las páginas inválidas protegidas contra accesos no autorizados.

Se utilizará inicialmente una región de memoria virtual reservada con `PROT_NONE`. Conforme las páginas sean solicitadas, el sistema podrá habilitar sus permisos de lectura o escritura.

Es importante distinguir entre la memoria virtual reservada y la memoria física aportada por cada nodo. Reservar un espacio de direcciones mediante `mmap` no significa que toda esa memoria se esté ocupando. La memoria física se utilizará conforme se materialicen las páginas.

### 3.3 Network Manager

El Network Manager administrará toda la comunicación entre los participantes.

Estará compuesto por tres elementos:

**Listener**

Hilo dedicado a escuchar conexiones TCP entrantes. Recibirá solicitudes de otros nodos y distribuirá los mensajes hacia los componentes encargados de procesarlos.

**Workers**

Conjunto de hilos encargados de procesar las solicitudes de red de manera concurrente.

Entre sus responsabilidades se encuentran:

- Procesar solicitudes de páginas.
- Enviar y recibir contenido de páginas.
- Procesar mensajes de invalidación.
- Atender solicitudes de incorporación de nodos.
- Intercambiar información de control.

**Heartbeat**

Componente encargado de verificar periódicamente la disponibilidad de los participantes mediante mensajes UDP.

Cada nodo enviará mensajes periódicos a los demás participantes y actualizará el estado de disponibilidad de su tabla de nodos.

### 3.4 Pager

El Pager será responsable de administrar la paginación bajo demanda y la coherencia de las páginas.

Sus componentes principales serán:

**SIGSEGV Handler**

Detectará accesos a páginas que no tengan permisos suficientes o que no estén disponibles localmente.

**On-demand Paging**

Determinará si una página debe solicitarse a otro nodo, cargarse desde el almacenamiento local o actualizar sus permisos.

**MSI Protocol**

Controlará los estados de las páginas y coordinará las operaciones de lectura, escritura e invalidación.

### 3.5 Data Structures and Tables

Cada nodo mantendrá estructuras de información que permitan conocer el estado local y global del sistema.

Se utilizarán las siguientes tablas:

| Estructura | Responsabilidad |
|---|---|
| Local Page Table | Información de las páginas conocidas y sus estados locales. |
| Node Table | Registro de los nodos participantes. |
| Assignment Table | Relación entre páginas y nodos propietarios. |
| Global Control Table | Información de control sobre la coherencia de las páginas. |
| Statistics | Estadísticas de uso y rendimiento. |

### 3.6 DSM API

El API proporcionará una interfaz de programación para que las aplicaciones puedan reservar, consultar y liberar regiones de memoria DSM.

Las aplicaciones no necesitarán conocer si una página está almacenada localmente o en otro nodo. El sistema se encargará de resolver los accesos mediante los mecanismos de paginación y comunicación.

---

# 4. Diseño de estructuras de datos

Las estructuras de datos deberán permitir identificar páginas, nodos, propietarios, estados de coherencia y asignaciones de memoria.

Para la implementación se utilizarán tipos de tamaño fijo de C++ cuando sea necesario intercambiar información entre nodos.

Algunos tipos de datos a utilizar:

- `uint8_t`: 1 byte.
- `uint16_t`: 2 bytes.
- `uint32_t`: 4 bytes.
- `uint64_t`: 8 bytes.
- `size_t`: tamaño dependiente de la arquitectura.
- `std::string`: cadenas de caracteres.
- `std::vector`: colecciones dinámicas.
- `std::unordered_map`: tablas de búsqueda.

Los tamaños indicados en esta sección corresponden a los campos individuales. El tamaño final de las estructuras en memoria dependerá de la alineación y el padding del compilador.

## 4.1 Identificador de nodo

Cada nodo tendrá un identificador único dentro del sistema DSM.

```cpp
using NodeId = uint64_t;
```

El identificador se generará al iniciar el nodo y se mantendrá durante su participación en el sistema.

La dirección IP y los puertos serán atributos independientes del identificador.

## 4.2 Información de un nodo

```cpp
struct NodeInfo {
    NodeId id;
    std::string node_name;
    std::string ip_address;

    uint16_t tcp_port;
    uint16_t heartbeat_port;

    uint64_t memory_size;
    uint32_t page_size;
};
```

Descripción:

| Campo | Tipo | Descripción |
|---|---|---|
| id | uint64_t | Identificador único del nodo. |
| node_name | string | Nombre legible. |
| ip_address | string | Dirección IPv4 anunciada. |
| tcp_port | uint16_t | Puerto TCP principal. |
| heartbeat_port | uint16_t | Puerto UDP de heartbeat. |
| memory_size | uint64_t | Memoria aportada al DSM, en bytes. |
| page_size | uint32_t | Tamaño de página; debe coincidir en todo el sistema. |

La disponibilidad y el último heartbeat se mantienen aparte (sección 18). La memoria usada se obtiene consultando a cada nodo.

## 4.3 Estados MSI

Se utilizará un enumerado para representar los estados de coherencia:

```cpp
enum class MSIState : uint8_t {
    MODIFIED = 0,
    SHARED   = 1,
    INVALID  = 2
};
```

Cada estado representa una condición diferente de acceso a la página.

- MODIFIED: el nodo mantiene la copia válida y exclusiva para escritura.
- SHARED: el nodo mantiene una copia válida de solo lectura.
- INVALID: la copia local no es válida o no está disponible.

## 4.4 Información de una página

```cpp
using PageId = uint64_t;

struct PageInfo {
    PageId page_id;
    RegionId region_id;
    NodeId owner_id;

    MSIState state;
    uint64_t version;
    bool locally_present;
    std::set<NodeId> sharers;

    uint32_t creator_pid;
    uint64_t allocation_order;
    NodeId creator_node;
    bool stored;
};
```

Descripción:

| Campo | Tipo | Descripción |
|---|---|---|
| page_id | uint64_t | Índice de la página en la ventana virtual local. |
| region_id | uint64_t | Región a la que pertenece. |
| owner_id | uint64_t | Nodo que aporta la página y mantiene su directorio. |
| state | MSIState | Estado MSI de la copia local. |
| version | uint64_t | Versión del contenido de la página. |
| locally_present | bool | Indica si existe una copia local. |
| sharers | set | Nodos que mantienen una copia compartida. |
| creator_pid | uint32_t | Proceso que pidió la memoria. |
| allocation_order | uint64_t | Orden de asignación en este nodo; puede tener saltos. |
| creator_node | uint64_t | Nodo de ese proceso; difiere del dueño si la memoria es prestada. |
| stored | bool | El dueño guarda el contenido vigente. Se calcula al consultar. |

En copias adjuntadas con `attach_region`, `creator_pid`, `allocation_order` y
`creator_node` valen cero.

La lista de nodos compartidores será mantenida por el propietario de la página.

La información sobre los compartidores podrá ser consultada mediante mensajes de control.

## 4.5 Tabla local de páginas

Cada nodo mantendrá una tabla de páginas para identificar las páginas que puede administrar o consultar.

```cpp
using LocalPageTable =
    std::unordered_map<PageId, PageInfo>;
```

Esta tabla permitirá realizar búsquedas por identificador de página.

## 4.6 Tabla de nodos

`NodeTable` es una clase con un mapa ordenado por `NodeId` y su propio mutex.

Almacena la información de todos los participantes conocidos por el nodo.

Su contenido será actualizado cuando se incorporen nuevos participantes o cuando se detecten cambios en su disponibilidad.

## 4.7 Regiones y asignaciones

```cpp
struct RegionDescriptor {
    RegionId region_id;
    NodeId owner_id;
    uint64_t size;
    uint32_t page_size;
};

struct RegionInfo {
    RegionDescriptor descriptor;
    uint64_t first_page;
    uint64_t page_count;
    uint32_t creator_pid;
    uint64_t allocation_order;
    NodeId creator_node;
};

```

La tabla de regiones (`RegionTable`) relaciona cada región con su dueño y con su
rango de páginas en la ventana local.
Cada dueño asigna solo páginas propias, por lo que no hay asignaciones duplicadas.

## 4.8 Tabla de control global

Se utilizará una tabla de control para almacenar la información necesaria para administrar las páginas y coordinar las operaciones de coherencia.

```cpp
struct GlobalPageControl {
    PageId page_id;
    RegionId region_id;
    NodeId owner_id;

    MSIState owner_state;
    uint64_t version;
    std::set<NodeId> sharers;

    // Nodo con la copia M; 0 si el dueño tiene el contenido vigente.
    NodeId current_holder;
    bool write_in_progress;
};
```

Esta información la mantiene únicamente el nodo propietario de cada página.

No existirá una única tabla global alojada en un servidor central. La información global se obtendrá consultando y combinando los registros de los distintos nodos.

## 4.9 Estadísticas

```cpp
struct StatisticsSnapshot {
    uint64_t pages_owned;
    uint64_t pages_shared;
    uint64_t page_faults;
    uint64_t coalesced_faults;

    uint64_t page_requests;
    uint64_t page_transfers;

    uint64_t bytes_sent;
    uint64_t bytes_received;

    uint64_t invalidations_sent;
    uint64_t invalidations_received;
};
```

Estas estadísticas permitirán evaluar el comportamiento del sistema durante las pruebas.

---

# 5. Gestión de memoria virtual y paginación bajo demanda

## 5.1 Reserva de memoria

Al iniciar, cada nodo reserva una **ventana virtual** (`window_size`) respaldada por
un archivo anónimo disperso. Se mapea dos veces: la vista protegida que usa la
aplicación y una vista interna de escritura.

```cpp
int fd = memfd_create("dsm", MFD_CLOEXEC);
ftruncate(fd, window);
void* view  = mmap(nullptr, window, PROT_NONE,
                   MAP_SHARED | MAP_NORESERVE, fd, 0);
void* alias = mmap(nullptr, window, PROT_READ | PROT_WRITE,
                   MAP_SHARED | MAP_NORESERVE, fd, 0);
```

`memory_size` limita las páginas que el nodo aporta como dueño. La ventana alberga
esas páginas y las copias de otros nodos; su tamaño no equivale a RAM usada.

La asignación de memoria física se realizará bajo demanda, evitando reservar RAM innecesariamente.

## 5.2 Protección de páginas

Inicialmente, las páginas que no estén disponibles localmente tendrán protección `PROT_NONE`.

Cuando una página se encuentre disponible para lectura, se utilizará:

```cpp
mprotect(page_address, page_size, PROT_READ);
```

Cuando el protocolo MSI permita escritura exclusiva:

```cpp
mprotect(
    page_address,
    page_size,
    PROT_READ | PROT_WRITE
);
```

Cuando una página sea invalidada:

```cpp
mprotect(page_address, page_size, PROT_NONE);
```

La modificación de permisos se realizará respetando los límites y la alineación del tamaño de página del sistema operativo.

## 5.3 Detección de fallos SIGSEGV

Se instalará un manejador de señales utilizando `sigaction` y la bandera `SA_SIGINFO`.

Esto permitirá obtener información sobre la dirección virtual que ocasionó el fallo.

Ejemplo conceptual:

```cpp
struct sigaction sa {};

sa.sa_sigaction = segv_handler;
sa.sa_flags = SA_SIGINFO;

sigemptyset(&sa.sa_mask);

sigaction(SIGSEGV, &sa, nullptr);
```

El manejador recibirá:

```cpp
void segv_handler(
    int signal,
    siginfo_t* info,
    void* context
);
```

A partir de `info->si_addr` se determinará la dirección que produjo el fallo.

El identificador de página se calculará utilizando el desplazamiento respecto a la dirección inicial de la región DSM:

```cpp
page_id = (fault_address - region_base) / page_size;
```

## 5.4 Procesamiento de fallos

El manejador de señales no ejecutará directamente operaciones de red, asignaciones dinámicas de memoria ni bloqueos de mutexes.

En su lugar, se utilizará un mecanismo de comunicación seguro entre el manejador y un hilo encargado de resolver los fallos.

El flujo propuesto será:

1. Un hilo de usuario intenta acceder a una página.
2. El kernel genera `SIGSEGV`.
3. El manejador identifica la dirección que produjo el fallo.
4. El manejador registra el evento mediante una operación segura para señales, como `write` sobre un descriptor de una tubería.
5. El hilo encargado de resolver fallos recibe el evento.
6. Se consulta el estado de la página.
7. Si es necesario, se solicita la página al propietario mediante TCP.
8. Se procesa la respuesta y se actualiza el contenido local.
9. Se establecen los permisos adecuados mediante `mprotect`.
10. Se notifica al hilo afectado para que continúe su ejecución.

Para implementar la espera del hilo afectado se utilizará un mecanismo de notificación mediante señales y una espera compatible con las restricciones de seguridad de los manejadores. La implementación deberá evitar que el hilo reintente el acceso antes de que la página esté lista.

## 5.5 Tipos de fallos

Se contemplan dos situaciones principales:

**Fallo de lectura**

Ocurre cuando un proceso intenta leer una página que no está disponible localmente.

El sistema consultará el propietario, solicitará una copia y, cuando sea posible, establecerá el estado SHARED.

**Fallo de escritura**

Ocurre cuando un proceso intenta escribir sobre una página que está protegida como solo lectura o que no está disponible localmente.

El sistema deberá solicitar acceso exclusivo y ejecutar el protocolo de invalidación sobre las demás copias existentes.

---

# 6. Diseño del protocolo de coherencia MSI

## 6.1 Descripción general

El protocolo MSI permitirá mantener la coherencia entre las copias de una misma página almacenadas en diferentes nodos.

Cada copia local tendrá uno de los siguientes estados:

| Estado | Significado | Permisos |
|---|---|---|
| Modified (M) | Copia exclusiva y modificada. | Lectura y escritura |
| Shared (S) | Copia sincronizada compartida. | Solo lectura |
| Invalid (I) | Copia no disponible o desactualizada. | Sin permisos |

El nodo propietario será responsable de coordinar las operaciones de coherencia correspondientes a su página.

## 6.2 Transiciones de estado

Las principales transiciones serán:

| Estado inicial | Evento | Acción | Estado final |
|---|---|---|---|
| I | Lectura | Solicitar página al propietario. | S |
| I | Escritura | Solicitar propiedad exclusiva. | M |
| S | Lectura | Utilizar copia local. | S |
| S | Escritura | Solicitar invalidación de otras copias. | M |
| M | Lectura remota | Compartir contenido y degradar al estado compartido. | S |
| M | Escritura local | Continuar utilizando la copia exclusiva. | M |
| M | Invalidación o transferencia de propiedad | Transferir contenido y actualizar estados. | I |

## 6.3 Lectura de una página

Cuando un nodo necesite leer una página:

1. Comprueba si tiene una copia válida.
2. Si se encuentra en estado S o M, permite la lectura.
3. Si se encuentra en estado I, envía `PAGE_REQUEST` al propietario.
4. El propietario consulta el estado MSI.
5. Si el propietario tiene la página en M, proporciona el contenido actualizado y realiza la transición correspondiente a S.
6. El nodo solicitante recibe `PAGE_DATA`.
7. Se actualiza su copia local y se establece el permiso de lectura.

El propietario registrará al nuevo nodo como compartidor.

## 6.4 Escritura de una página

Cuando un nodo necesite escribir sobre una página:

1. Comprueba el estado local.
2. Si está en M, puede escribir directamente.
3. Si está en S o I, solicita acceso exclusivo.
4. El propietario identifica los nodos que mantienen copias compartidas.
5. Envía mensajes `INVALIDATE` a los participantes correspondientes.
6. Cada nodo invalida su copia local mediante `mprotect(PROT_NONE)`.
7. Los participantes responden con `INVALIDATE_ACK`.
8. El propietario confirma que se puede conceder el acceso exclusivo.
9. El nodo solicitante recibe la página y los permisos correspondientes.
10. El nodo pasa al estado M.

La escritura solamente podrá comenzar cuando se haya completado la invalidación de las copias anteriores.


## 6.5 Control de versiones

Cada página mantendrá un número de versión (`uint64_t`) que aumentará cuando se complete una operación de escritura.

Este valor permitirá detectar respuestas desactualizadas y ayudar a validar que las transferencias correspondan a la versión esperada.

El propietario será responsable de mantener la versión vigente.

---

# 7. Capa de red y protocolo de mensajería

## 7.1 Comunicación TCP

TCP será utilizado para los mensajes de control y transferencia de páginas.

Cada nodo tendrá un puerto TCP de escucha.

El Network Listener Thread recibirá las conexiones entrantes y distribuirá las solicitudes entre los hilos de procesamiento.

Se utilizará un protocolo de mensajes estructurado, con una cabecera de tamaño fijo y un contenido de longitud variable.

## 7.2 Formato general de mensajes

Se propone la siguiente estructura lógica:

```cpp
struct MessageHeader {
    uint32_t magic;
    uint16_t version;
    uint16_t type;

    uint32_t payload_size;

    uint64_t message_id;

    uint64_t sender_id;
    uint64_t receiver_id;

    uint32_t flags;
    uint32_t reserved;
};
```

Tamaño de la cabecera:

| Campo | Tamaño |
|---|---:|
| magic | 4 bytes |
| version | 2 bytes |
| type | 2 bytes |
| payload_size | 4 bytes |
| message_id | 8 bytes |
| sender_id | 8 bytes |
| receiver_id | 8 bytes |
| flags | 4 bytes |
| reserved | 4 bytes |
| **Total** | **44 bytes** |

La cabecera tendrá un tamaño lógico de 44 bytes. Se utilizará serialización explícita para evitar diferencias de alineación, padding y representación entre compiladores y arquitecturas.

Todos los campos numéricos del protocolo utilizarán orden de bytes de red (*network byte order*).

El campo `magic` permitirá identificar mensajes pertenecientes al protocolo DSM.

El campo `version` permitirá identificar la versión del protocolo.

El campo `type` indicará el tipo de mensaje.

El campo `payload_size` indicará la longitud del contenido adicional.

El campo `message_id` permitirá identificar cada solicitud y relacionar respuestas con sus solicitudes originales.

## 7.3 Tipos de mensajes

Se definen los siguientes 24 tipos (`MessageType` en `include/protocol.hpp`).
Toda la comunicación de control, páginas y consultas comparte el único socket TCP
en `tcp_port`; no existe un puerto de control separado. El heartbeat usa UDP.

| Código | Mensaje | Transporte | Descripción |
|---:|---|---|---|
| 1 | JOIN_REQUEST | TCP | Solicita incorporación al sistema. |
| 2 | JOIN_RESPONSE | TCP | Responde a una solicitud de incorporación. |
| 3 | NODE_ANNOUNCE | TCP | Anuncia un nuevo nodo a los participantes. |
| 4 | NODE_LIST_REQUEST | TCP | Solicita la lista de participantes conocidos. |
| 5 | NODE_LIST_RESPONSE | TCP | Devuelve información de nodos conocidos. |
| 6 | PAGE_REQUEST | TCP | Solicita una página (lectura o escritura). |
| 7 | PAGE_DATA | TCP | Transfiere el contenido y la versión de una página. |
| 8 | INVALIDATE | TCP | Solicita invalidar una copia remota. |
| 9 | INVALIDATE_ACK | TCP | Confirma una invalidación. |
| 10 | PAGE_RELEASE | TCP | Devuelve una copia al dueño, por liberación o desalojo. |
| 11 | STATUS_REQUEST | TCP | Solicita secciones del estado del nodo. |
| 12 | STATUS_RESPONSE | TCP | Devuelve texto con las secciones solicitadas. |
| 13 | ERROR_RESPONSE | TCP | Informa sobre un error de protocolo o de página. |
| 14 | HEARTBEAT | UDP | Informa que un nodo continúa activo. |
| 15 | NODE_LEAVE | TCP | Notifica la salida ordenada de un nodo. |
| 16 | NODE_LEAVE_ACK | TCP | Confirma la salida del nodo. |
| 17 | REGION_INFO_REQUEST | TCP | Consulta una región por identificador y dueño. |
| 18 | REGION_INFO_RESPONSE | TCP | Devuelve la descripción de la región. |
| 19 | REGION_LIST_REQUEST | TCP | Solicita las regiones propias de un nodo. |
| 20 | REGION_LIST_RESPONSE | TCP | Devuelve las regiones propias del nodo (omite la memoria prestada). |
| 21 | MEMORY_ALLOC_REQUEST | TCP | Pide hasta `max_pages` (u64) para el proceso `creator_pid` (u32). |
| 22 | MEMORY_ALLOC_RESPONSE | TCP | Tramo concedido: región, dueño, tamaño y page_size. Error OUT_OF_MEMORY si no hay páginas. |
| 23 | MEMORY_FREE_REQUEST | TCP | Devuelve un tramo (`region_id`, u64). Solo lo acepta de quien lo pidió. |
| 24 | MEMORY_FREE_RESPONSE | TCP | Confirma la devolución, sin payload. |

El código `13` (`ERROR_RESPONSE`) transporta los códigos de la sección 7.9.
Los mensajes 15 a 20 se añadieron para la salida ordenada y el descubrimiento
de regiones; los 21 a 24, para la memoria distribuida (sección 20). La versión
actual del protocolo es 8 y el payload máximo es 64 MiB.

## 7.4 Mensaje JOIN_REQUEST

Se utilizará cuando un nodo nuevo desee incorporarse al sistema.

El payload es una lista con un único `NodeInfo` (sección 4.2): el del solicitante.

El nodo existente valida la solicitud (incluido `page_size`) y responde con
`JOIN_RESPONSE` y `NODE_LIST_RESPONSE`. La versión del protocolo viaja en la cabecera.

## 7.5 Mensaje PAGE_REQUEST

Se utilizará para solicitar el contenido o los permisos de una página.

```cpp
struct PageRequest {
    PageId page_id;
    RegionId region_id;
    uint64_t region_offset;

    uint8_t access_type;
};
```

En la red, la página se identifica por `(region_id, region_offset)`; `page_id` solo
correlaciona la respuesta con la página local del solicitante.

El campo `access_type` permitirá distinguir entre solicitudes de lectura y escritura.

Valores:

- 0: READ.
- 1: WRITE.

## 7.6 Mensaje PAGE_DATA

Permitirá transferir el contenido de una página y la información necesaria para actualizar su estado local.

```cpp
struct PageData {
    PageId page_id;
    RegionId region_id;
    uint64_t region_offset;

    uint64_t version;
    uint8_t state;
    uint32_t data_size;

    // Contenido de la página enviado como payload.
};
```

El contenido de la página se transmitirá como un bloque adicional al mensaje.

Para una página de 4096 bytes, el payload de datos tendrá exactamente 4096 bytes.

## 7.7 Mensaje INVALIDATE

Se utilizará para notificar a un nodo que su copia local de una página debe invalidarse.

```cpp
struct InvalidateMessage {
    PageId page_id;
    RegionId region_id;
    uint64_t region_offset;

    uint64_t new_version;
    NodeId new_owner;       // Nodo al que se concede el acceso.
    uint8_t target_state;   // INVALID, o SHARED si solo se degrada la copia M.
};
```

El receptor deberá:

1. Identificar la página.
2. Quitar permisos con `mprotect` (`PROT_NONE`, o `PROT_READ` si se degrada a S).
3. Actualizar su tabla local.
4. Si tenía el contenido vigente, devolverlo en `PAGE_DATA`.
5. Enviar `INVALIDATE_ACK`.

## 7.8 Mensaje HEARTBEAT

Se utilizará para informar periódicamente que un nodo continúa disponible.

Se propone un paquete UDP compacto:

```cpp
struct HeartbeatMessage {
    uint64_t node_id;

    uint64_t timestamp;

    uint32_t sequence_number;
};
```

Tamaño lógico: 20 bytes.

El campo `sequence_number` permitirá identificar mensajes repetidos o desordenados.

## 7.9 Manejo de errores

El protocolo deberá contemplar los siguientes errores:

| Código | Error | Descripción |
|---:|---|---|
| 1 | INVALID_MESSAGE | Mensaje inválido. |
| 2 | UNKNOWN_NODE | Nodo desconocido. |
| 3 | PAGE_NOT_FOUND | Página inexistente. |
| 4 | ACCESS_DENIED | Operación no permitida. |
| 5 | INVALID_STATE | Estado MSI inesperado. |
| 6 | OUT_OF_MEMORY | Memoria disponible insuficiente. |
| 7 | NODE_UNAVAILABLE | Nodo no disponible. |
| 8 | VERSION_MISMATCH | Versión de página incorrecta. |
| 9 | TIMEOUT | Tiempo de espera agotado. |
| 10 | PROTOCOL_MISMATCH | Versiones de protocolo incompatibles. |

La respuesta a cada mensaje usa los siguientes códigos. `INVALID_MESSAGE` se
aplica a cualquier mensaje mal formado, y `UNKNOWN_NODE` a un `receiver_id`
ajeno cuando la cabecera lo especifica.

| Mensaje | Errores posibles |
|---|---|
| JOIN_REQUEST / JOIN_RESPONSE | INVALID_MESSAGE, PROTOCOL_MISMATCH, INVALID_STATE |
| NODE_ANNOUNCE | INVALID_MESSAGE, PROTOCOL_MISMATCH, INVALID_STATE |
| NODE_LEAVE / NODE_LEAVE_ACK | INVALID_MESSAGE, UNKNOWN_NODE |
| NODE_LIST_REQUEST / NODE_LIST_RESPONSE | INVALID_MESSAGE, OUT_OF_MEMORY |
| PAGE_REQUEST / PAGE_DATA | INVALID_MESSAGE, PAGE_NOT_FOUND, INVALID_STATE |
| INVALIDATE / INVALIDATE_ACK | INVALID_MESSAGE, INVALID_STATE |
| PAGE_RELEASE | INVALID_MESSAGE, PAGE_NOT_FOUND, INVALID_STATE |
| STATUS_REQUEST / STATUS_RESPONSE | INVALID_MESSAGE, INVALID_STATE |
| REGION_INFO_REQUEST / REGION_INFO_RESPONSE | INVALID_MESSAGE, PAGE_NOT_FOUND, INVALID_STATE |
| REGION_LIST_REQUEST / REGION_LIST_RESPONSE | INVALID_MESSAGE, PAGE_NOT_FOUND, INVALID_STATE |
| MEMORY_ALLOC_REQUEST / MEMORY_ALLOC_RESPONSE | INVALID_MESSAGE, OUT_OF_MEMORY |
| MEMORY_FREE_REQUEST / MEMORY_FREE_RESPONSE | INVALID_MESSAGE, PAGE_NOT_FOUND, INVALID_STATE |
| HEARTBEAT | Sin respuesta: los datagramas inválidos se descartan. |

Los errores de tiempo de espera (`TIMEOUT`) y de nodo no disponible
(`NODE_UNAVAILABLE`) los determina el solicitante, no el receptor.

---

# 8. Modelo de concurrencia y sincronización

## 8.1 Modelo de hilos

Cada nodo ejecutará múltiples hilos con responsabilidades independientes.

Se propone la siguiente distribución:

| Hilo | Responsabilidad |
|---|---|
| Main Thread | Inicialización y administración del nodo. |
| TCP Listener | Aceptar conexiones entrantes. |
| Network Workers | Procesar mensajes de control, invalidaciones y consultas. |
| Page Workers | Atender PAGE_REQUEST, PAGE_RELEASE y la asignación o devolución de memoria. |
| Heartbeat Thread | Enviar y recibir mensajes de disponibilidad. |
| Fault Workers | Resolver los fallos de página detectados (cuatro hilos). |
| Application Threads | Ejecutar las aplicaciones que utilizan el DSM. |

La cantidad de hilos de procesamiento de red podrá configurarse.

## 8.2 Sincronización

Debido a que varios hilos podrán consultar y modificar simultáneamente las tablas de control, se utilizarán mecanismos de sincronización.

Se implementarán:

- Mutexes POSIX mediante `pthread_mutex_t`.
- Semáforos POSIX mediante `sem_t`.
- Variables de condición cuando sean necesarias.
- Operaciones atómicas para contadores y estados que lo permitan.

Se propone proteger las estructuras de la siguiente manera:

| Estructura | Mecanismo |
|---|---|
| Tablas de páginas y regiones | Semáforo POSIX binario y mutex de tablas. |
| Estado y directorio de cada página | Mutex por página. |
| Caché de copias remotas | Mutex propio; puede tomarse con el de una página, nunca al revés. |
| Node Table | Mutex de nodos. |
| Statistics | Mutex. |
| Cola de fallos | Pipe; mutex solo entre los workers que leen. |

Se evitará utilizar un único mutex global para todas las operaciones, debido a que podría limitar la concurrencia y generar tiempos de espera innecesarios.

## 8.3 Prevención de interbloqueos

Se establecerán las siguientes reglas:

1. Los mutexes deberán adquirirse siguiendo un orden consistente.
2. No se mantendrán bloqueos de tablas mientras se espera una respuesta de red.
3. Las solicitudes de red tendrán tiempos máximos de espera.
4. Las operaciones de invalidación utilizarán identificadores de solicitud.
5. Los hilos no deberán esperar indefinidamente por respuestas de otros nodos.
6. Los mensajes duplicados deberán poder identificarse mediante `message_id`.
7. Las operaciones sobre una misma página deberán serializarse cuando sea necesario.

Se prestará especial atención a las operaciones MSI que involucren varios nodos, ya que podrían producir esperas circulares si no se establecen reglas claras de adquisición de bloqueos.

## 8.4 Comunicación entre SIGSEGV y los hilos de procesamiento

El manejador de señales tendrá restricciones especiales.

No realizará operaciones de red, asignaciones dinámicas, operaciones de entrada/salida complejas ni bloqueos tradicionales.

Se utilizará una tubería de comunicación entre el manejador y el Fault Handler Worker.

La escritura de eventos mediante `write` permite utilizar una operación compatible con manejadores de señales.

El procesamiento de las solicitudes, incluyendo sockets, semáforos y mutexes, se realizará desde el hilo de trabajo.

---

# 9. Diseño inicial del API DSM

## 9.1 Objetivo

El API permitirá que las aplicaciones utilicen el espacio de memoria compartida sin necesitar conocer los mecanismos internos de distribución, comunicación y coherencia.

Se propone desarrollar una interfaz en C++ basada en una clase principal `DSM` y una abstracción `DSMRegion`.

Las aplicaciones utilizarán esta interfaz para inicializar el sistema, crear regiones de memoria, acceder a sus datos y liberar los recursos.

## 9.2 Tipos principales

```cpp
using DSMRegionId = uint64_t;

enum class DSMAccess {
    READ,
    WRITE,
    READ_WRITE
};

enum class DSMError {
    SUCCESS,
    INITIALIZATION_ERROR,
    OUT_OF_MEMORY,
    INVALID_REGION,
    INVALID_ACCESS,
    NETWORK_ERROR,
    NODE_UNAVAILABLE,
    PAGE_FAULT_ERROR,
    INTERNAL_ERROR,
    NOT_INITIALIZED,
    ALREADY_INITIALIZED,
    BUSY,
    INVALID_THREAD
};
```

## 9.3 Clase DSM

Interfaz inicial propuesta (la implementada está en la sección 9.8):

```cpp
class DSM {
public:

    static DSMError initialize(
        const std::string& config_path
    );

    static DSMRegion create_region(
        size_t size,
        DSMAccess access
    );

    static DSMError release_region(
        DSMRegionId region_id
    );

    static DSMError shutdown();

    static DSMStatistics get_statistics();

    static DSMNodeInfo get_local_node();

    static std::vector<DSMNodeInfo> get_nodes();
};
```

## 9.4 Clase DSMRegion

Representará una región de memoria compartida.

```cpp
class DSMRegion {
public:

    DSMRegionId get_id() const;

    size_t get_size() const;

    bool read(size_t offset, void* buffer, size_t size) const;

    bool write(size_t offset, const void* buffer, size_t size);

    bool valid() const;
};
```

`read()` y `write()` copian bytes dentro de los límites de la región; devuelven `false` si el rango no cabe, si la región fue liberada o si el worker no pudo resolver una página. Internamente acceden a la dirección virtual local mediante los mecanismos de protección de memoria y paginación bajo demanda.

## 9.5 Descripción de funciones

| Función | Descripción | Entrada | Salida |
|---|---|---|---|
| initialize | Inicializa el nodo DSM y sus componentes. | Ruta del archivo `.conf`. | Estado de inicialización. |
| create_region | Solicita una nueva región de memoria compartida. | Tamaño y permisos. | Objeto DSMRegion. |
| release_region | Libera una región previamente creada. | Identificador de región. | Código de resultado. |
| shutdown | Finaliza ordenadamente el nodo DSM. | Ninguna. | Código de resultado. |
| get_statistics | Obtiene estadísticas locales. | Ninguna. | Estructura de estadísticas. |
| get_local_node | Obtiene información del nodo local. | Ninguna. | Información del nodo. |
| get_nodes | Obtiene la lista de nodos conocidos. | Ninguna. | Vector de nodos. |
| get_id | Obtiene el identificador de una región. | Ninguna. | Identificador. |
| get_size | Obtiene el tamaño de una región. | Ninguna. | Tamaño en bytes. |
| read | Copia bytes desde un desplazamiento de la región. | Desplazamiento, buffer y tamaño. | Éxito o error DSM. |
| write | Copia bytes hacia un desplazamiento de la región. | Desplazamiento, buffer y tamaño. | Éxito o error DSM. |
| valid | Comprueba si la región es válida. | Ninguna. | Valor booleano. |

## 9.6 Ejemplo de utilización

El siguiente ejemplo muestra el uso esperado del API desde una aplicación independiente:

```cpp
#include "dsm.hpp"
#include <iostream>

int main() {

    DSMError result =
        DSM::initialize("dsm.conf");

    if (result != DSMError::SUCCESS) {
        std::cerr << "Error initializing DSM\n";
        return 1;
    }

    auto region = DSM::create_region(4096 * 100);

    if (!region.valid()) {
        std::cerr << "Error creating region\n";
        DSM::shutdown();
        return 1;
    }

    for (int i = 0; i < 1000; i++) {
        const int value = i;
        if (!region.write(i * sizeof(int), &value, sizeof(value))) {
            std::cerr << "Error writing DSM\n";
            return 1;
        }
    }

    int first = 0;
    if (!region.read(0, &first, sizeof(first))) {
        std::cerr << "Error reading DSM\n";
        return 1;
    }
    std::cout << "First value: " << first << '\n';

    DSM::release_region(region.get_id());

    DSM::shutdown();

    return 0;
}
```

Este ejemplo representa la interfaz deseada. La implementación interna será responsable de resolver los fallos de página y sincronizar los accesos entre nodos.

### 9.7 Consideraciones del API

El acceso mediante copias acotadas evita exponer punteros que queden colgando tras una liberación.

Se aplican las siguientes restricciones:

- Las regiones tendrán un tamaño definido al momento de crearse.
- `read()` y `write()` validan que el rango completo quepa en la región.
- Un `DSMRegion` copiado comparte el handle; `release_region(id)` y `shutdown()` invalidan todas sus copias.
- No se transmiten direcciones entre nodos. Se transmiten identificadores de región, desplazamientos y datos.
- Las operaciones de sincronización entre hilos de aplicación deberán utilizar los mecanismos definidos por el DSM.

El API podrá ampliarse durante los siguientes prototipos según las necesidades de las aplicaciones de validación.

### 9.8 API implementada en el hito 3.1

La cabecera pública es `include/dsm.hpp` y la biblioteca es `build/libdsm.a`. Las aplicaciones no necesitan incluir las cabeceras de red, páginas o señales. `apps/dsm_app.cpp` muestra cómo crear una región o adjuntar una región remota mediante `DSM::attach_region(region_id, owner_id)`.

#### API público completo

| Función | Resultado | Errores (`DSMError`) |
|---|---|---|
| `DSM::initialize(config)` | Prepara el runtime del proceso. | SUCCESS, ALREADY_INITIALIZED, BUSY, INITIALIZATION_ERROR, OUT_OF_MEMORY, NETWORK_ERROR |
| `DSM::create_region(size, access)` | Región contigua; pide a otros nodos lo que no cabe localmente. | SUCCESS, NOT_INITIALIZED, INVALID_ACCESS, INVALID_REGION, OUT_OF_MEMORY |
| `DSM::attach_region(id, owner)` | Copia local de una región remota. | SUCCESS, NOT_INITIALIZED, INVALID_REGION, NODE_UNAVAILABLE, NETWORK_ERROR |
| `DSM::release_region(id)` | Libera la región o desadjunta la copia. | SUCCESS, NOT_INITIALIZED, INVALID_REGION, BUSY, NETWORK_ERROR |
| `DSM::shutdown()` | Cierra el runtime en el hilo de `initialize`. | SUCCESS, INVALID_THREAD, BUSY, NETWORK_ERROR |
| `DSM::get_statistics()` | Contadores locales del proceso. | SUCCESS |
| `DSM::get_local_node()` | Identidad y puertos del nodo local. | SUCCESS |
| `DSM::get_nodes()` | Snapshot de participantes conocidos. | SUCCESS |
| `DSM::get_active_nodes()` | Nodo local y participantes confirmados por heartbeat. | SUCCESS |
| `DSM::get_regions()` | Regiones propias y copias adjuntadas. | SUCCESS |
| `DSM::get_region_layout(id)` | Tramos de la región y nodo que aporta cada uno. | SUCCESS, NOT_INITIALIZED, INVALID_REGION |
| `DSM::get_remote_regions(owner)` | Regiones propias de `owner`. | SUCCESS, INVALID_REGION, NODE_UNAVAILABLE, NETWORK_ERROR |
| `DSM::last_error()` / `last_error_message()` | Estado del último error del hilo. | Cualquiera de los anteriores |
| `DSMRegion::get_id()` / `get_size()` | Identificador y tamaño redondeado. | Sin error propio |
| `DSMRegion::read(offset, buffer, size)` | Copia bytes de la región. | SUCCESS, INVALID_REGION, PAGE_FAULT_ERROR |
| `DSMRegion::write(offset, buffer, size)` | Copia bytes a la región. | SUCCESS, INVALID_REGION, PAGE_FAULT_ERROR |
| `DSMRegion::valid()` | Comprueba que el handle local siga vivo. | Sin error propio |
| `DSMThread()` / `valid()` | Registra al hilo adicional mientras accede a DSM. | `valid()` es false si el hilo no se registró |

```sh
./build_manual.sh
./test_manual.sh
./build/dsm_app config/dsm.conf
```

La aplicación crea una región, escribe 42 y muestra los identificadores del nodo y de la región. Permanece activa hasta recibir Enter. En otra terminal se puede ejecutar:

```sh
./build/dsm_app /ruta/al/segundo.conf REGION_ID OWNER_ID
```

El segundo archivo debe configurar otro puerto TCP, el mismo `page_size` y `bootstrap_nodes` apuntando a la dirección y puerto del primer nodo. La segunda aplicación lee 42, escribe 43, devuelve los datos al dueño y termina. Al pulsar Enter en la primera se imprime 43 y se liberan sus recursos.

También se puede compilar una aplicación fuera de los targets del proyecto:

```sh
g++ -std=c++17 -Iinclude apps/dsm_app.cpp build/libdsm.a -pthread -o /tmp/dsm_app
```

Contrato de esta versión:

- Existe un runtime DSM por proceso. `initialize` y `shutdown` deben ejecutarse en el mismo hilo. El hilo inicial queda preparado automáticamente para los fallos de página.
- Cada hilo adicional debe mantener una guardia `DSMThread` durante sus accesos a memoria DSM y comprobar `valid()`. La guardia se crea y destruye en ese hilo. `shutdown` devuelve `BUSY` si todavía existen guardias o llamadas pendientes; la aplicación debe reunir sus hilos antes de apagar DSM.
- Solo se admite `DSMAccess::READ_WRITE`. `READ` y `WRITE` devuelven `INVALID_ACCESS` porque todavía no se imponen permisos por región.
- Los tamaños se redondean al tamaño de página configurado. `read()` y `write()` copian bytes y validan los límites; la aplicación sincroniza sus accesos concurrentes.
- Copiar un `DSMRegion` copia su handle; destruirlo no libera la región. `release_region(id)` y `shutdown()` invalidan todas sus copias locales; las copias invalidadas devuelven `INVALID_REGION`.
- Antes de liberar una región se deben detener sus accesos y las otras operaciones sobre ella. Desadjuntar una región remota devuelve cualquier contenido modificado al dueño mediante `PAGE_RELEASE`. Liberarla en el dueño invalida las copias remotas y destruye la región; sus usuarios deben coordinar ese cierre. `valid()` comprueba la vida del handle local, no la disponibilidad del dueño remoto.
- Los espacios liberados se limpian y pueden reutilizarse; los rangos libres contiguos se fusionan. Si una liberación explícita falla por timeout, conserva el handle para reintentar. `shutdown` informa `NETWORK_ERROR` si no puede devolver los datos y mantiene el runtime vivo para reintentarlo.
- `last_error()` y `last_error_message()` pertenecen al hilo que realizó la última llamada. Las consultas devuelven snapshots de nodos y estadísticas.
- Se mantienen las restricciones actuales: Linux x86-64, uso reservado de `SIGUSR1`, sin persistencia ni recuperación de datos ante la caída del dueño. El protocolo usa la versión 8; todos los nodos deben recompilarse con la misma revisión.

---

### 9.9 Consultas locales y globales del hito 3.2

La consola admite `nodes --active`, `memory --global`, `pages --global` y `stats --global`. Los comandos sin opciones conservan sus consultas locales. Desde el hito 3.3, `nodes --active` filtra la tabla local de disponibilidad mantenida por el heartbeat y no realiza consultas TCP; `nodes` muestra además el estado `ACTIVE`/`SUSPECT`/`UNAVAILABLE` y la antigüedad del último heartbeat.

El cliente externo descubre participantes mediante `NODE_LIST_REQUEST` y consulta a cada uno con `STATUS_REQUEST`:

```sh
./build/dsm_status 127.0.0.1 27400 --memory
./build/dsm_status 127.0.0.1 27400 --global
./build/dsm_status 127.0.0.1 27400 --global --memory
./build/dsm_status 127.0.0.1 27400 --global --pages
./build/dsm_status 127.0.0.1 27400 --global --stats
./build/dsm_status 127.0.0.1 27400 --global --nodes
bash scripts/demo_local.sh
```

`--global` sin otra selección muestra memoria, páginas y estadísticas. `--global --nodes` comprueba disponibilidad sin pedir esas secciones. `--all` incluye también memoria e historial. Las tablas alinean los encabezados con sus valores y convierten bytes a KB o MB usando divisores de 1024; las líneas `total_...` conservan los enteros exactos en bytes o contadores.

`--html` genera un archivo en el directorio actual con el mismo texto de la
consulta, y `--open` lo abre con `xdg-open` (implica `--html`). El nombre es
`dsm-global-<IPv4>-<puerto>.html` para `--global` y
`dsm-node-<IPv4>-<puerto>.html` en caso contrario, de modo que varios nodos en
una misma máquina no se sobrescriban. El texto se escapa antes de incrustarlo
en el HTML porque las líneas `node_name` y `error` provienen de participantes
remotos. Las líneas de página incluyen `pid=` (proceso que creó la región) y
`order=` (orden de asignación local), `node=` (nodo de ese proceso) y `stored=`
(si el dueño guarda el contenido vigente). Los tres primeros son cero en las copias
adjuntadas con `attach_region`.

`STATUS_FLAG_MEMORY` utiliza el bit `0x08` y solicita `memory_configured`, `memory_reserved`, `memory_pages_total`, `memory_pages_used` y `memory_pages_free`. La memoria configurada conserva el tamaño solicitado; la reservada incluye el redondeo a páginas. Las páginas usadas son las que el nodo aporta como dueño, a procesos propios o de otros nodos, aunque estén en estado I. Las copias adjuntas no consumen aporte: ocupan la ventana virtual (`window_size`). Estos valores describen la reserva virtual DSM, no el consumo físico de RAM.

La agregación suma únicamente respuestas válidas y completas. Cada nodo conserva su fila y, si falla, aparece como `NO CONSULTADO`, con su nombre, identificador, dirección y causa. `global_partial=si` indica que los totales cubren solo los nodos consultados. Una respuesta con campos faltantes, repetidos o inválidos tampoco se suma. La consulta trabaja con una lista de participantes y snapshots tomados sucesivamente; no representa una instantánea atómica de todo el sistema.

Los contadores globales son sumas locales. `pages_total` y `pages_shared` pueden contar varias copias de una misma página lógica. Por ejemplo, una página en S en A, B y C aporta 3 al total `pages_shared`. Los bytes enviados y recibidos se suman por separado y describen tráfico de páginas, no toda la comunicación administrativa.

`NetworkManager::query_status(node, flags, error)` devuelve texto o una cadena vacía con la causa del fallo. Comparte el plazo configurado de `request_timeout_ms` entre conexión, envío y recepción, sin mantener locks durante la espera. El cliente externo consulta secuencialmente con un plazo total de cinco segundos para el descubrimiento y todos los participantes.

El cliente termina con código 0 cuando obtiene una consulta completa, 2 cuando imprime resultados parciales y 1 si no logra descubrir participantes u ocurre un error de argumentos. Debe consultarse una dirección inicial disponible.

Con el heartbeat del hito 3.3, un proceso terminado con `SIGKILL` se marca `UNAVAILABLE` cuando vence `heartbeat_timeout_ms` más un intervalo de verificación. Las consultas globales conservan su fila para informar la caída, pero no abren una conexión TCP: `query_status` falla de inmediato con la causa del heartbeat. Los nodos desconocidos y los que están en `SUSPECT` todavía se consideran disponibles.

La bandera STATUS se añadió en la versión 6 del protocolo; la actual es la 8. Todos los nodos y clientes deben recompilarse. La demo comprueba tres nodos con nueve copias locales de páginas, tres páginas propias y tres páginas usadas. Las pruebas verifican además totales parciales al matar un nodo y timeouts ante un participante detenido.

### 9.10 Descubrimiento de regiones del hito 3.4

La aplicación de validación no recibe los identificadores de región por línea
de comandos. Cada participante descubre las regiones de sus pares mediante dos
consultas añadidas a `include/dsm.hpp`:

```cpp
struct DSMRegionInfo {
    DSMRegionId id = 0;
    DSMNodeId owner_id = 0;
    std::size_t size = 0;
    uint32_t page_size = 0;
};

static std::vector<DSMRegionInfo> get_regions();
static std::vector<DSMRegionInfo> get_remote_regions(DSMNodeId owner_id);
```

`get_regions()` devuelve las regiones conocidas en la tabla local del Pager:
tanto las propias como las copias remotas que este nodo ya adjuntó. El vector
se ordena por `region_id` para que la salida sea reproducible.

`get_remote_regions(owner_id)` envía `REGION_LIST_REQUEST` al participante,
filtra la respuesta para conservar solamente las regiones cuyo `owner_id`
coincide con el nodo consultado y devuelve sus descriptores. Un nodo puede
conocer copias de otros dueños; esas copias no se presentan como propias. Si el
dueño no está en la tabla o el heartbeat lo marcó `UNAVAILABLE` se devuelve
`NODE_UNAVAILABLE`; si la consulta TCP falla se devuelve `NETWORK_ERROR`. Una
lista vacía con `last_error()==SUCCESS` significa que el participante no tiene
regiones propias. Si `owner_id` es el nodo local, la consulta se responde con la
tabla del Pager, sin abrir TCP.

La consulta reutiliza `REGION_LIST_REQUEST`/`REGION_LIST_RESPONSE`, ya usados por
la demo interna del hito 2.7. La lista omite la memoria que el nodo presta a otros.

### 9.11 Aplicaciones de la API

Además de `dsm_app` (un valor escalar), `dsm_validate` (sección 19) y `dsm_stress`,
el proyecto incluye una aplicación de matrices que usa solamente la API pública:

- `dsm_matrix <config> --create <filas> <columnas> [<hold-ms>]` y
  `dsm_matrix <config> --attach <region_id> <owner_id> <filas> <columnas>`
  crean o adjuntan una matriz de enteros de 64 bits e informan la suma de cada fila.
  El adjunto escribe el total en la casilla `filas*columnas`, separada de los datos, y
  el creador lo lee tras la espera opcional.

`dsm_stress <config> [--nodes N] [--threads T] [--rounds R] [--hold-ms MS]` agota la memoria de **todo el cluster** desde un nodo: reserva hasta `OUT_OF_MEMORY`, escribe, verifica e incrementa cada página con varios hilos, muestra cuánto usa en cada nodo, mantiene la carga para consultarla y la libera.

`dsm_app` y `dsm_matrix` también aceptan `--auto` en lugar de `<region_id> <owner_id>`. Tras incorporarse por bootstrap, recorren `get_nodes()` y `get_remote_regions()` y adjuntan la región remota más pequeña que quepa en el tamaño que la aplicación necesita (desempate por `region_id`), con una espera de cinco segundos. No añade mensajes ni cambia el protocolo; la elección es convencional porque las regiones aún no tienen nombre.

Cualquier número de nodos puede adjuntar la misma región: todos leen las mismas
casillas de datos y escriben el mismo valor en la casilla de resultado, por lo
que MSI deja un resultado estable sin cerrojos de aplicación. La prueba `apps`
de `test_manual.sh` lanza un dueño y `DSM_TEST_ATTACHERS` adjuntos (3 por
defecto) por aplicación. Comprueba que todos calculan la misma suma, que la
escritura remota reaparece en el dueño y que se registran fallos y transferencias
de página.

# 10. Archivo de configuración

## 10.1 Descripción

El sistema utilizará un archivo de configuración general denominado `dsm.conf`.

Este archivo permitirá establecer los parámetros necesarios para ejecutar los nodos sin modificar el código fuente.

La configuración no fija una cantidad de nodos. `bootstrap_nodes` indica una semilla y `node_addresses` puede listar todos los participantes conocidos como semillas alternativas; ninguno de los dos es obligatorio.

Se utilizarán parámetros para definir los puertos, el tamaño de página, la cantidad de memoria aportada y los intervalos de comunicación.

## 10.2 Ejemplo de configuración

```ini
[general]
node_name=node1
memory_size=104857600
page_size=4096
window_size=68719476736

[network]
bind_address=127.0.0.1
tcp_port=27400
heartbeat_port=27401

[discovery]
bootstrap_nodes=
# Opcional: participantes disponibles, separados por coma (host:puerto).
node_addresses=192.168.1.10:27400,192.168.1.11:27400

[heartbeat]
interval_ms=1000
timeout_ms=5000

[network_workers]
worker_count=4
max_connections=256

[paging]
request_timeout_ms=5000
remote_cache_pages=0
```

## 10.3 Descripción de parámetros

| Parámetro | Tipo | Valor inicial | Descripción |
|---|---|---|---|
| node_name | string | node1 | Nombre descriptivo del nodo. |
| memory_size | uint64_t | 104857600 | Memoria que aporta el nodo, en bytes. La RAM se ocupa al usarla. |
| page_size | uint32_t | 4096 | Tamaño de página en bytes. |
| window_size | uint64_t | 68719476736 | Espacio virtual para páginas propias y copias remotas. No consume RAM. |
| remote_cache_pages | uint64_t | 0 | Copias remotas residentes; `0` = páginas que aporta el nodo. Mínimo efectivo 16. |
| bind_address | string | 127.0.0.1 | Dirección donde se escucharán conexiones. |
| tcp_port | uint16_t | 5000 | Puerto principal TCP. |
| heartbeat_port | uint16_t | 0 o 27401 | Puerto UDP de heartbeat. `0` solicita un puerto efímero; la plantilla remota usa 27401. |
| bootstrap_nodes | string | Vacío | Semilla inicial en formato `host:puerto`. |
| node_addresses | list | Vacío | Participantes disponibles (`host:puerto`, separados por coma). Se prueban en orden como semillas junto con `bootstrap_nodes`; basta que uno responda. |
| interval_ms | uint32_t | 1000 | Intervalo entre heartbeats. |
| timeout_ms | uint32_t | 5000 | Tiempo para considerar sospechoso un nodo. |
| worker_count | uint32_t | 4 | Cantidad de hilos de procesamiento de red. |
| max_connections | uint32_t | 256 | Máximo de conexiones TCP concurrentes; las demás esperan en la cola del kernel. |
| request_timeout_ms | uint32_t | 5000 | Tiempo máximo de espera de solicitudes. |

Los valores presentados son iniciales y podrán ajustarse según los resultados de las pruebas.

## 10.4 Inicio de nodos

El primer nodo podrá iniciar el sistema sin especificar un nodo semilla:

```bash
./dsm_node --config dsm.conf
```

Los siguientes nodos podrán incorporarse indicando un participante existente:

```bash
./dsm_node --config dsm.conf \
    --bootstrap 192.168.1.10:5000
```

Cada nodo podrá utilizar un archivo de configuración diferente, siempre que los parámetros generales del protocolo sean compatibles.

El tamaño de página y la versión del protocolo deberán coincidir entre los participantes de un mismo sistema DSM.

---

# 11. Administración y consulta de información

Cada nodo deberá permitir consultar información local y global.

Las consultas locales utilizarán las tablas mantenidas por el propio participante.

Las consultas globales se realizarán mediante solicitudes a los nodos conocidos y la combinación de las respuestas obtenidas.

Los comandos administrativos son:

| Comando | Descripción |
|---|---|
| `nodes` | Muestra los nodos conocidos. |
| `nodes --active` | Muestra los nodos considerados disponibles. |
| `memory` | Muestra el uso de memoria local. |
| `memory --global` | Muestra el uso de memoria del sistema. |
| `pages` | Muestra la tabla local de páginas. |
| `pages --global` | Consulta información de páginas de todos los nodos. |
| `stats` | Muestra estadísticas del nodo local. |
| `stats --global` | Muestra estadísticas globales. |
| `history` | Incorporaciones y cambios de disponibilidad observados. |
| `info` | Configuración, identidad y resumen local. |
| `quit` | Cierra el nodo. |

La salida deberá mostrar, como mínimo:

- Identificador y dirección IP del nodo.
- Memoria total aportada.
- Memoria utilizada y disponible.
- Cantidad de páginas asignadas.
- Cantidad de páginas compartidas.
- Cantidad de páginas modificadas.
- Cantidad de fallos de página.
- Transferencias de memoria.
- Invalidaciones realizadas y recibidas.

La información global podrá ser incompleta si algún nodo no responde. En ese caso, se deberá indicar qué participantes no pudieron ser consultados.

---

# 12. Manejo de errores y disponibilidad

## 12.1 Detección de nodos no disponibles

El mecanismo de heartbeat permitirá detectar participantes que dejan de responder.

Cada nodo enviará mensajes periódicos a los participantes conocidos.

Si transcurre el tiempo configurado sin recibir mensajes, el nodo será marcado inicialmente como sospechoso.

Después de realizar verificaciones adicionales podrá considerarse no disponible.

Es importante distinguir entre un nodo caído y una interrupción temporal de red.

## 12.2 Pérdida de conexión

Cuando se pierda una conexión TCP:

1. Se registrará el error.
2. Se actualizará la información de disponibilidad del participante.
3. Se cancelarán o marcarán como fallidas las solicitudes pendientes relacionadas con ese nodo.
4. Se evitará utilizar información de disponibilidad desactualizada.
5. Se notificará al usuario cuando una operación no pueda completarse.

## 12.3 Limitaciones iniciales

La arquitectura inicial no garantiza la recuperación de una página modificada si su único propietario desaparece antes de transferir o replicar su contenido.

Por lo tanto, la disponibilidad de los nodos y la integridad de los datos son problemas relacionados, pero diferentes.

La detección de fallos será parte del diseño inicial. La redundancia de datos y la recuperación ante pérdida de nodos podrán implementarse como una extensión.

---

# 13. Diagramas de secuencia

## 13.1 Incorporación de un nodo

```mermaid
sequenceDiagram
    participant N as Nodo nuevo
    participant B as Nodo bootstrap
    participant P as Otros participantes

    N->>B: JOIN_REQUEST
    B-->>N: JOIN_RESPONSE
    B-->>N: NODE_LIST_RESPONSE
    N->>N: Actualizar Node Table
    B->>P: NODE_ANNOUNCE (sin confirmación)
    P->>P: Actualizar Node Table y heartbeat
```

## 13.2 Lectura de una página

```mermaid
sequenceDiagram
    participant A as Aplicación
    participant N1 as Nodo solicitante
    participant N2 as Nodo propietario

    A->>N1: Leer página
    N1->>N1: Detectar SIGSEGV
    N1->>N1: Resolver fallo
    N1->>N2: PAGE_REQUEST (READ)
    N2->>N2: Consultar estado MSI
    N2-->>N1: PAGE_DATA
    N1->>N1: Actualizar copia local
    N1->>N1: mprotect(PROT_READ)
    N1-->>A: Continuar ejecución
```

## 13.3 Escritura de una página compartida

```mermaid
sequenceDiagram
    participant A as Aplicación
    participant N1 as Nodo solicitante
    participant N2 as Nodo propietario
    participant N3 as Nodo compartidor

    A->>N1: Escribir página
    N1->>N1: Detectar SIGSEGV
    N1->>N2: Solicitud WRITE
    N2->>N3: INVALIDATE
    N3->>N3: mprotect(PROT_NONE)
    N3-->>N2: INVALIDATE_ACK
    N2-->>N1: PAGE_DATA (M)
    N1->>N1: Actualizar estado MSI
    N1->>N1: mprotect(PROT_READ | PROT_WRITE)
    N1-->>A: Continuar ejecución
```

## 13.4 Asignación de memoria de otros nodos

```mermaid
sequenceDiagram
    participant A as Aplicación
    participant N1 as Nodo local
    participant N2 as Par 1
    participant N3 as Par 2

    A->>N1: create_region(tamaño)
    N1->>N1: Tomar páginas locales libres
    N1->>N2: MEMORY_ALLOC_REQUEST (cuota)
    N2-->>N1: MEMORY_ALLOC_RESPONSE (tramo)
    N1->>N3: MEMORY_ALLOC_REQUEST (cuota)
    N3-->>N1: MEMORY_ALLOC_RESPONSE (tramo)
    N1->>N1: Mapear los tramos contiguos
    N1-->>A: Una sola región
```

## 13.5 Desalojo de una copia remota

```mermaid
sequenceDiagram
    participant N1 as Nodo que usa la página
    participant N2 as Nodo dueño

    N1->>N1: Se supera remote_cache_pages
    N1->>N1: mprotect(PROT_NONE) de la más antigua
    N1->>N2: PAGE_RELEASE (contenido si estaba en M)
    N2->>N2: Guardar contenido y quitar al nodo del directorio
    N2-->>N1: Confirmación
```

---

# 14. Organización del código fuente

El proyecto se organiza en los siguientes módulos:

```text
├── build_manual.sh, test_manual.sh
├── config/    dsm.conf, remote-node.conf.template
├── include/   cabeceras; la pública es dsm.hpp
├── src/       config, demo_app, dsm, dsm_node, fault_queue, heartbeat, main,
│              memory_manager, network, node, pager, protocol,
│              signal_handler, status_report
├── apps/      dsm_app, dsm_matrix, dsm_stress, dsm_validate,
│              status_client, auto_attach.hpp
├── scripts/   demo_local.sh, demo_final.sh, demo_remote.sh
├── tests/     13 pruebas C++ y 3 en Python
└── docs/      design, api, build, manual_ejecutables, manual_usuario, remote
```

### 14.1 Responsabilidades de los módulos

| Archivo | Responsabilidad |
|---|---|
| main.cpp | `dsm_node`: argumentos, inicialización y consola. |
| dsm.cpp | API pública, regiones y ciclo de vida. |
| dsm_node.cpp | Une pager y red; asignación y devolución de memoria entre nodos. |
| node.cpp | Identidad y tabla de nodos. |
| network.cpp | Sockets TCP, hilos de red y solicitudes. |
| protocol.cpp | Serialización de mensajes. |
| pager.cpp | Tablas de páginas, paginación, MSI y caché remota. |
| memory_manager.cpp | Ventana virtual y permisos. |
| heartbeat.cpp | Disponibilidad de nodos mediante UDP. |
| signal_handler.cpp, fault_queue.cpp | SIGSEGV, cola de fallos y workers. |
| status_report.cpp | Consultas locales y globales. |
| config.cpp | Archivo `.conf`. |
| demo_app.cpp | Aplicación interna de `--demo-app`. |

---

# 15. Consideraciones de implementación

Para mantener una arquitectura modular y facilitar las pruebas, se establecen las siguientes consideraciones:

1. El sistema deberá compilarse en Linux utilizando un compilador compatible con C++17 o superior.
2. La comunicación deberá realizarse mediante sockets BSD utilizando TCP y UDP.
3. Los hilos se implementarán mediante Pthreads.
4. Se utilizarán semáforos POSIX para coordinar los eventos entre componentes.
5. Las regiones virtuales se reservarán utilizando `mmap`.
6. Los permisos de memoria se controlarán mediante `mprotect`.
7. La detección de fallos de acceso se realizará mediante `sigaction`.
8. Las estructuras de datos deberán protegerse ante accesos concurrentes.
9. Los mensajes de red deberán utilizar serialización explícita.
10. Las transferencias de páginas deberán verificar su tamaño y versión.
11. Las operaciones de coherencia deberán evitar condiciones de carrera.
12. Se utilizarán identificadores lógicos para representar regiones y páginas, evitando transmitir direcciones virtuales entre nodos.

## 15.1 Consideración sobre la memoria compartida

El espacio de memoria DSM será una abstracción lógica.

Cada proceso tendrá su propia representación virtual local, por lo que no se asumirán direcciones virtuales idénticas entre diferentes computadoras.

Las operaciones de comunicación utilizarán identificadores de región y desplazamientos relativos.

Por ejemplo, en lugar de enviar la dirección virtual de una variable, se transmitirá:

- Identificador de región.
- Identificador de página.
- Desplazamiento dentro de la página.
- Contenido correspondiente.

Esto permitirá que cada nodo utilice una dirección virtual diferente para representar la misma ubicación lógica del sistema.

## 15.2 Consideración sobre las operaciones de escritura

El protocolo MSI garantizará coherencia de páginas, pero no implica por sí mismo que varias operaciones de escritura concurrentes sobre diferentes posiciones de una misma página puedan ejecutarse sin coordinación.

Las aplicaciones deberán utilizar los mecanismos de sincronización disponibles para evitar condiciones de carrera entre sus hilos.

# 16. Plan de implementación

El desarrollo se realizará progresivamente mediante los prototipos establecidos para el proyecto.

## 16.1 Prototipo 1

Se espera desarrollar:

- Inicialización de nodos.
- Lectura del archivo de configuración.
- Comunicación TCP entre dos o más nodos.
- Incorporación dinámica de participantes.
- Envío y recepción de mensajes.
- Reserva de memoria mediante `mmap`.

## 16.2 Prototipo 2

Se espera incorporar:

- Manejo de fallos `SIGSEGV`.
- Resolución de fallos de página.
- Transferencia de páginas.
- Transiciones MSI.
- Invalidación de copias.
- Sincronización entre hilos.

## 16.3 Entrega final

Se espera contar con:

- API funcional.
- Integración de todos los módulos.
- Consultas de información local y global.
- Estadísticas.
- Aplicaciones de validación.
- Pruebas con múltiples computadoras físicas.
- Documentación técnica completa.

## Sincronización implementada en el hito 2.6

Las tablas del Pager están protegidas por un semáforo POSIX binario
(`sem_t`, inicializado con valor 1) y por un `std::mutex`. `TableGuard` toma
siempre el semáforo antes que el mutex y libera ambos en orden inverso, incluso
si una operación lanza una excepción. El mutex de tablas se libera antes de
tomar el mutex de una página. Cada página protege su estado MSI, directorio,
respaldo y fallo pendiente con su propio mutex; los snapshots toman un solo
mutex de página a la vez. El semáforo se destruye en `~Pager()`.

Los hilos que coinciden en un fallo esperan su misma condición y reciben el
mismo resultado, incluido un error. El primer hilo realiza la solicitud remota;
los demás reutilizan la página instalada. Una promoción de lectura a escritura
puede necesitar una segunda solicitud.

Antes de llamar al fetcher o invalidator se libera el mutex de página.
`write_in_progress` reserva la operación del directorio mientras espera la red.
Las invalidaciones entrantes pueden retirar una copia aunque tenga una descarga
pendiente; esperar esa descarga antes de confirmar produciría un ciclo.

NodeTable, ConnectionHistory y Statistics tienen mutexes independientes.
Sus métodos no llaman a otros componentes mientras mantienen el bloqueo.
Statistics puede actualizarse bajo el mutex de página, pero sus snapshots no
toman mutexes del Pager. El mutex de red solo protege colas, descriptores y
estado de ejecución; se libera antes de procesar un mensaje o esperar la red.

FaultWorker utiliza cuatro hilos por defecto. La lectura de cada evento del pipe
se protege entre workers; el handler de SIGSEGV sigue escribiendo sin mutex.
La red utiliza `worker_count` hilos para control y otros `worker_count` para
PAGE_REQUEST, PAGE_RELEASE, MEMORY_ALLOC_REQUEST y MEMORY_FREE_REQUEST, con una
conexión por solicitud. Así no ocupan los hilos que reciben INVALIDATE o JOIN. El
solicitante cierra sin `TIME_WAIT` cuando ya recibió la respuesta, para no agotar
los puertos efímeros con miles de páginas.

PAGE_REQUEST e INVALIDATE comparten un plazo de `request_timeout_ms` entre
conexión, envío y recepción. PAGE_DATA y su INVALIDATE_ACK comparten el mismo
plazo; recibir fragmentos no lo reinicia. Las esperas de fallos y directorio
también tienen límite. Los callbacks se configuran antes de iniciar los hilos;
los hilos de aplicación deben terminar antes de detener FaultWorker o liberar
la memoria.

La coherencia de páginas no hace atómicas operaciones como `x = x + 1`.
La aplicación debe proteger esas operaciones compuestas entre sus propios hilos.

---

# 18. Heartbeat y disponibilidad (hito 3.3)

## 18.1 Objetivo y alcance

El heartbeat informa periódicamente que cada participante continúa vivo y permite
marcarlo como sospechoso o no disponible cuando deja de responder. Se implementa
en `include/heartbeat.hpp` y `src/heartbeat.cpp`, y `NetworkManager` lo inicia y
detiene junto con la red TCP.

La disponibilidad es informativa y se mantiene separada de `NodeInfo` y de la
tabla de nodos. Un nodo puede seguir en la tabla conocida después de una caída;
el estado de disponibilidad es el que bloquea nuevas operaciones. Los nodos
desconocidos y los que están en `SUSPECT` se consideran disponibles para no
interrumpir el sistema por una pérdida aislada de datagramas.

## 18.2 Paquete UDP

Se envía un datagrama UDP con el payload binario de 20 bytes de la sección 7.8,
sin el framing de 44 bytes usado por TCP:

| Campo | Tipo | Desplazamiento |
|---|---|---:|
| `node_id` | uint64_t | 0 |
| `timestamp` | uint64_t | 8 |
| `sequence_number` | uint32_t | 16 |

Todos los enteros se serializan en orden de bytes de red. `timestamp` es la hora
del emisor en milisegundos y `sequence_number` aumenta en cada ronda de envío;
el receptor conserva el último número observado para identificar duplicados o
mensajes desordenados. Un datagrama de tamaño distinto o con `node_id=0` se
descarta.

`serialize_heartbeat` y `deserialize_heartbeat` viven en `protocol.cpp` y se
prueban de forma independiente del socket.

## 18.3 Socket, hilo y puerto efímero

Cada nodo abre un socket `SOCK_DGRAM` en `bind_address:heartbeat_port`. El valor
`heartbeat_port=0` solicita al sistema operativo un puerto efímero; el puerto real
se obtiene con `getsockname` y se publica en el `NodeInfo` local antes de
incorporarse a la tabla. Esto permite ejecutar varios nodos en localhost sin
compartir el mismo puerto UDP y se usa en las pruebas automáticas.
`config/dsm.conf` deja `heartbeat_port=0` para facilitar varias instancias
locales; la plantilla `config/remote-node.conf.template` fija 27401 para los
clusters de la sección 19.

Un solo hilo atiende el socket. En cada iteración:

1. Llama a un `PeerProvider` que devuelve la tabla de nodos actual; los nodos
   nuevos se registran con su `ip_address:heartbeat_port`.
2. Si venció el intervalo, envía el mismo datagrama a todos los pares conocidos.
3. Drena los datagramas pendientes y actualiza `last_seen`, secuencia y estado.
4. Revisa las edades y aplica transiciones de disponibilidad.

El hilo usa `poll` con esperas de hasta 50 ms para no retrasar la detección ni el
apagado. `observe` también se invoca al aceptar una incorporación o un anuncio, y
`forget` al recibir `NODE_LEAVE`, para no esperar al siguiente ciclo.

## 18.4 Estados y umbrales

```cpp
enum class AvailabilityState : uint8_t {
    ACTIVE      = 0,
    SUSPECT     = 1,
    UNAVAILABLE = 2,
};
```

Con `heartbeat_interval_ms` y `heartbeat_timeout_ms` de la configuración:

- `ACTIVE`: se recibió un heartbeat dentro del timeout.
- `SUSPECT`: pasó `heartbeat_timeout_ms` sin heartbeat.
- `UNAVAILABLE`: pasó `heartbeat_timeout_ms + heartbeat_interval_ms` sin
  heartbeat; se añade un intervalo como verificación adicional.
- `ACTIVE` de nuevo: cualquier heartbeat válido recupera al nodo.

El temporizador usa `std::chrono::steady_clock`, por lo que no depende de la
hora del sistema ni de los relojes de otras máquinas. La tabla guarda `last_seen`,
la última secuencia, si se recibió al menos un heartbeat y el estado actual.

`HeartbeatManager` expone `state`, `available` y `snapshot`. `NetworkManager` los envuelve con `availability`,
`node_available`, `availability_snapshot`, `active_nodes`, `confirmed_nodes` y `heartbeat_port`.

## 18.5 Historial y consola

Cada transición se registra en `ConnectionHistory` con los eventos:

| Evento | Transición |
|---|---|
| `NODE_SUSPECT` | `ACTIVE` → `SUSPECT` |
| `NODE_UNAVAILABLE` | `SUSPECT` (o `ACTIVE`) → `UNAVAILABLE` |
| `NODE_RECOVERED` | `SUSPECT`/`UNAVAILABLE` → `ACTIVE` |

El historial conserva el `NodeInfo` del participante, por lo que la caída y la
recuperación se ven con `dsm_status <ip> <puerto> --history` y con el comando
`history` de la consola.

La consola muestra en `nodes` las columnas `Estado` y `Ultimo`:

- `ACTIVE`, `SUSPECT` o `UNAVAILABLE`;
- `hace N ms` desde el último heartbeat, `sin heartbeat` si todavía no llegó, o
  `local` para el propio nodo.

`nodes --active` usa la tabla local de disponibilidad y excluye únicamente los
nodos `UNAVAILABLE`. No abre conexiones TCP ni modifica la tabla de nodos. Las
consultas `memory --global`, `pages --global` y `stats --global` mantienen la
agregación del hito 3.2: un nodo no disponible aparece como `NO CONSULTADO` y no
se suma a los totales, pero su fila se conserva para explicar el resultado
parcial.

## 18.6 Fallo rápido de operaciones

Antes de abrir una conexión, `fetch_page`, `release_page`, `invalidate`,
`query_region`, `query_regions`, `query_status`, `alloc_memory` y `free_memory` consultan la disponibilidad del
destino. Si está `UNAVAILABLE`, devuelven error de inmediato con la causa
`no disponible segun heartbeat`, sin esperar el timeout TCP. Esto evita que una
consulta global o un fallo de página queden bloqueados por un nodo que el
heartbeat ya declaró caído.

La incorporación, el anuncio y la salida usan TCP directamente y no se bloquean
por el estado de disponibilidad: un nodo que vuelve debe poder reincorporarse y
recuperarse.

## 18.7 Pruebas y aceptación

`tests/test_heartbeat.cpp` verifica:

- serialización de exactamente 20 bytes y rechazo de tamaños inválidos;
- puerto efímero con `heartbeat_port=0`;
- recepción de heartbeats entre dos gestores;
- transición `ACTIVE` → `SUSPECT` → `UNAVAILABLE` al detener un emisor;
- recuperación a `ACTIVE` al reiniciar el emisor con el mismo `NodeId` y puerto;
- olvido de un nodo con `forget`.

`tests/test_console.py` verifica con procesos reales:

- `nodes --active` local con los tres nodos;
- `SIGKILL` de C detectado como `NODE_UNAVAILABLE` y excluido de
  `nodes --active`;
- consulta global parcial con C marcado como `NO CONSULTADO`;
- `SIGSTOP`/`SIGCONT` de B: caída detectada, consulta con un solo participante y
  recuperación con `NODE_RECOVERED`.

La suite completa se ejecuta con:

```sh
./build_manual.sh
./test_manual.sh
```

## 18.8 Limitaciones

- La disponibilidad no elimina automáticamente al nodo de la tabla; una
  reincorporación con un `NodeId` nuevo se agrega como un participante distinto.
- El heartbeat no recupera páginas ni regiones de un dueño caído. Esa sigue
  siendo una limitación documentada de esta entrega.
- La detección depende de que el tráfico UDP llegue. En redes con filtrado de
  puertos hay que abrir el rango TCP y el puerto UDP configurado.
- La tabla de disponibilidad es local a cada nodo; no se replica ni se somete a
  consenso.

---

# 19. Validación final y despliegue multimáquina (hito 3.4)

## 19.1 Alcance

El hito 3.4 cierra la entrega final de la sección 16.3 con una aplicación que
usa exclusivamente la API pública, una demo local con caída y reincorporación,
y el procedimiento para ejecutar el sistema en computadoras separadas.

La validación comprueba:

- creación y compartición de varias regiones y páginas;
- escritura determinista desde varios hilos;
- checksums locales y remotos calculados sobre los mismos bytes;
- descubrimiento de las regiones de cada dueño sin pasar identificadores a mano;
- caída abrupta de un observador y reincorporación con un `NodeId` nuevo;
- el mismo resultado en varias máquinas con la configuración adecuada.

No se agrega persistencia ni recuperación de datos cuando cae el dueño de una
región. Esa limitación se mantiene y la demo final no la presenta como resuelta.

## 19.2 Aplicación `dsm_validate`

El ejecutable `build/dsm_validate` se compila desde `apps/dsm_validate.cpp` y
solo incluye `dsm.hpp`. No usa `DSMNode`, `Pager`, `NetworkManager` ni cabeceras
internas.

```sh
./build/dsm_validate <config> [opciones]
```

| Opción | Descripción | Default |
|---|---|---|
| `--pages <n>` | Páginas por región propia. | 4 |
| `--threads <n>` | Hilos de escritura y verificación. | 2 |
| `--regions <n>` | Regiones propias; `0` crea un observador. | 1 |
| `--expect-nodes <n>` | Participantes totales que deben conocerse. | 1 |
| `--expect-peers <n>` | Pares con regiones que se deben verificar. | 0 |
| `--membership-timeout-ms <n>` | Espera máxima por participantes. | 15000 |
| `--verify-timeout-ms <n>` | Espera máxima de verificación. | 20000 |
| `--hold-ms <n>` | Tiempo activo después de `RESULT OK`. | 0 |
| `--seed <n>` | Semilla del patrón determinista. | 20261126 |

Cada nodo crea `--regions` regiones de `--pages * page_size` bytes. El patrón de
cada byte se deriva con FNV-1a de la semilla, el `RegionId` y el desplazamiento
dentro de la región. Por eso cualquier participante puede calcular los bytes
esperados de una región ajena sin recibir un archivo de referencia.

La escritura se reparte por páginas entre los hilos solicitados. Cada página
pertenece a un solo hilo, de modo que no hay dos escritores sobre los mismos
bytes. Cada hilo crea su propia guardia `DSMThread` y comprueba `valid()` antes
de tocar la memoria DSM. La verificación también usa hilos y vuelve a leer la
memoria con `DSMThread`; así se ejercitan los fallos de página, la transferencia
y la invalidación desde varios hilos.

El checksum de una página es FNV-1a de sus bytes. El de una región pliega los
checksums de sus páginas en orden. La aplicación:

1. escribe las regiones propias;
2. verifica byte a byte el patrón y calcula el checksum local;
3. espera a que se conozcan `--expect-nodes` participantes;
4. descubre con `get_remote_regions` las regiones propias de cada par;
5. las adjunta con `attach_region` y verifica sus páginas;
6. repite la verificación de un par hasta `--verify-timeout-ms` si el dueño
   todavía está escribiendo o si una página acaba de ser invalidada;
7. imprime los checksums y termina con código 0 si todo coincide.

Un par con cero regiones propias, como un observador, no se cuenta en
`--expect-peers`; solo se cuentan los pares con regiones verificadas. Esto evita
confundir un observador con un dueño que todavía no terminó de crear su región.

Formato estable de salida:

```text
[validate] node=A id=... page_size=4096 pages=4 threads=2 regions=1 seed=424242
[checksum] source=local region=... owner=... pages=4 bytes=16384 value=0x...
[validate] local regions=1 pages=4 bytes=16384
[checksum] source=remote region=... owner=... pages=4 bytes=16384 value=0x... peer=B
[validate] peer name=B id=... regions=1 verified
[validate] remote peers=2 regions=2 bytes=32768
[validate] RESULT OK
```

Los scripts comparan las líneas `[checksum]` por `region` y exigen un único
valor. Si la validación falla se imprime `[validate] RESULT FALLO: ...` y el
código es 1. Después de `RESULT OK`, un error de `shutdown` al devolver copias
de solo lectura a un dueño que ya se retiró se informa como aviso y no cambia el
resultado de la validación.

## 19.3 Demo final local

`scripts/demo_final.sh` ejecuta cuatro procesos en localhost con puertos
distintos y `heartbeat_port = tcp_port + 1`:

- A, B y C son dueños: cada uno crea una región de cuatro páginas y la escribe
  con dos hilos.
- D es observador (`--regions 0`): verifica las regiones de A, B y C.
- Los cuatro comparan checksums: cada región aparece cuatro veces con el mismo
  valor.
- Se mata D con `SIGKILL`. El heartbeat lo marca `UNAVAILABLE` y
  `dsm_status --global --nodes` muestra la consulta parcial.
- D vuelve a arrancar con los mismos puertos y un `NodeId` nuevo. Verifica otra
  vez las tres regiones y reproduce exactamente los mismos checksums.

```sh
bash scripts/demo_final.sh [puerto_base]
```

El puerto base es 28400. La demo termina con código 0 solo si los 12 checksums
iniciales coinciden, la caída se detecta y la reincorporación verifica las tres
regiones. Se ejecuta como prueba `final_demo` en `test_manual.sh`.

El observador se elige para la caída porque no es dueño de datos. Matar un dueño
seguiría perdiendo su región: el sistema no implementa recuperación ante la
caída del dueño.

## 19.4 Despliegue en computadoras separadas

La guía completa está en `docs/remote.md`. Los elementos incluidos son:

- `config/remote-node.conf.template`, con marcadores para nombre, IP, puertos y
  semilla;
- `scripts/demo_remote.sh`, que genera la configuración de un nodo y ejecuta
  `dsm_validate`;
- instrucciones de firewall para `ufw`;
- comandos de la prueba de estrés en varias máquinas.

Ejemplo de tres máquinas:

```sh
# 192.168.1.10, nodo semilla
bash scripts/demo_remote.sh --name A --bind 192.168.1.10

# 192.168.1.11
bash scripts/demo_remote.sh --name B --bind 192.168.1.11 \
    --bootstrap 192.168.1.10:27400

# 192.168.1.12
bash scripts/demo_remote.sh --name C --bind 192.168.1.12 \
    --bootstrap 192.168.1.10:27400
```

Reglas de despliegue:

- `bind_address` debe ser la IPv4 de la máquina que los demás pueden alcanzar.
  `0.0.0.0` solo sirve para escuchar; el nodo anunciaría `127.0.0.1` y el
  cluster remoto no podría volver a conectarse.
- El nodo semilla deja `bootstrap_nodes` vacío; los demás apuntan a su
  `IP:puerto TCP`.
- Todos los nodos deben usar el mismo `page_size`, la misma versión del
  protocolo (7) y binarios compilados desde la misma revisión.
- Se necesita TCP de entrada en `tcp_port` (27400 por defecto) y UDP de entrada
  en `heartbeat_port` (27401).
- El heartbeat usa `steady_clock`; no requiere sincronizar relojes entre
  máquinas.

Para probar la caída en un cluster, se puede ejecutar un observador
(`--regions 0 --peers 2`) en una cuarta máquina, matarlo con `SIGKILL`, esperar
`timeout_ms + interval_ms` y volver a lanzar el mismo comando. No se debe matar
un dueño si se espera conservar su región.

## 19.5 Pruebas y aceptación

`tests/test_validate.py` inicia tres dueños en localhost, cada uno con tres
páginas y dos hilos, y comprueba:

- código 0 y `RESULT OK` en los tres procesos;
- exactamente un checksum local y dos remotos por nodo;
- tres regiones observadas por los tres nodos;
- un único valor de checksum por región.

`tests/test_apps.py` ejerce `dsm_matrix` con un dueño y
`DSM_TEST_ATTACHERS` adjuntos (3 por defecto); la configuración del primer
adjunto incluye una semilla caída antes de la válida para comprobar el reintento
de `node_addresses`.
`scripts/demo_final.sh` se ejecuta además como prueba `final_demo` y cubre la
caída `SIGKILL` y la reincorporación. `tests/test_remote_alloc.cpp` cubre la memoria
distribuida y `test_apps.py` incluye un cluster de 5 `dsm_node` y un `dsm_stress`.
La suite completa queda en 18 pruebas:

```sh
./build_manual.sh
./test_manual.sh
```

## 19.6 Limitaciones de la validación

- FNV-1a detecta corrupción y discrepancias de contenido; no es una función
  criptográfica ni protege contra un participante malicioso.
- La verificación remota espera a que el dueño termine de escribir, pero no
  establece una barrera global entre todos los nodos. El patrón es determinista,
  así que una escritura completa posterior produce el mismo checksum.
- `dsm_validate` espera que sus regiones quepan en el nodo que las crea. Si una se
  reparte, los demás solo descubren el tramo de ese nodo.
- La demo final usa un observador para la caída. La recuperación de una región
  cuyo dueño cae sigue fuera del alcance de esta entrega.
- La guía remota asume conectividad IPv4 directa entre las máquinas; no cubre
  NAT, túneles ni descubrimiento por nombres DNS.

## 19.7 Resultados medidos y problemas encontrados

Resultados obtenidos en este entorno (Linux x86-64, localhost, GCC con las
opciones de `build_manual.sh`):

| Ejecución | Resultado |
|---|---|
| `./test_manual.sh` | 18/18 pruebas superadas |
| prueba `apps` (incluye estrés de 6 procesos, 16 páginas por nodo) repetida 6 veces | 6/6 |
| prueba `validation` repetida 10 veces (revisión anterior, protocolo 6) | 10/10 |

La duración total de la suite es de aproximadamente 37 segundos;
`final_demo` aporta buena parte. El estrés con 100 MiB por nodo y el uso en
máquinas físicas separadas no están medidos.

Problemas encontrados durante la implementación:

- La prueba de validación terminaba con `SIGSEGV` de forma intermitente. La
  causa no era la coherencia MSI, sino un cierre fallido: `Runtime::close()`
  dejaba los hilos de red y heartbeat en marcha; al destruir `Runtime`, el nodo
  se destruía antes que la red y un worker entraba en `Pager::find_region_page()`
  sobre un Pager ya liberado. `~Runtime()` fuerza `stop()` de ambos servicios
  tras un cierre fallido, antes de destruir los miembros. El mismo escenario se
  repitió diez veces sin fallos.
- La prueba de concurrencia asumía que el solicitante veía una transferencia de
  página, pero el dueño podía satisfacer la solicitud desde su copia. Se
  comprobó que el fallo también ocurría en la revisión inicial y se ajustó la
  aserción para exigir la transferencia en el nodo solicitante.
- Las pruebas de fallo provocan `SIGSEGV` intencionalmente; con ASan se acepta
  `SIGABRT` como salida equivalente porque el sanitizer intercepta la señal.
- No es posible producir evidencia real de ejecución en máquinas físicas
  separadas desde este entorno. `docs/remote.md` describe el procedimiento, los
  puertos y las configuraciones, pero esa prueba queda pendiente de ejecutarse
  en el cluster destino; aquí solo se han verificado tres nodos en localhost.

---

# 20. Memoria distribuida

## 20.1 Asignación

`create_region` usa la memoria local si alcanza. Si no, toma las páginas locales
libres y pide el resto a los nodos activos con `MEMORY_ALLOC_REQUEST`. Cada ronda
reparte lo pendiente en cuotas iguales; un nodo puede conceder menos y deja de
participar en la siguiente. Si el cluster no alcanza, se devuelve lo obtenido y
la llamada termina en `OUT_OF_MEMORY`.

Cada tramo es una región cuyo dueño es el nodo que aporta la memoria: su
directorio MSI vive allí. Los tramos se mapean en direcciones contiguas y la
aplicación ve una sola región, identificada por su primer tramo. La tabla de
páginas registra el proceso (`pid`), el nodo que pidió la memoria (`node`) y el
orden de asignación (`order`).

## 20.2 Ventana virtual y caché

El aporte (`memory_size`) limita las páginas propias; la ventana (`window_size`)
limita lo que se puede mapear. Ambas vistas, la protegida de la aplicación y la
interna de escritura, comparten un `memfd` disperso. `install_page` copia por la
vista interna y concede permisos al final con `mprotect`.

Un nodo conserva hasta `remote_cache_pages` copias remotas. Al superarlas, la más
antigua se devuelve con `PAGE_RELEASE` (FIFO): los datos residen en los nodos que
aportan la memoria. Durante la devolución, un fallo local sobre esa página espera
el ACK. El campo `stored=si` indica que el dueño guarda el contenido vigente.

## 20.3 Liberación y limitaciones

`release_region` y `shutdown` devuelven cada tramo con `MEMORY_FREE_REQUEST`. Si
el solicitante cae, la memoria queda ocupada hasta que el dueño la necesite:
entonces recupera los tramos cuyo solicitante salió o está `UNAVAILABLE`.

- Si cae o sale un nodo que presta memoria, se pierden los datos que guardaba.
- Otro proceso adjunta cada tramo por su `(region_id, owner_id)`; una región
  repartida no se adjunta completa con una sola llamada.
- Las regiones son de quien las pide: `memory --global` cuenta páginas asignadas. Que
  el dato resida en el dueño lo indica `stored=`; si las copias remotas caben en la
  caché, no hay desalojo y siguen en el nodo que las usa.
- Si vence el plazo de un `PAGE_RELEASE` de desalojo, el mensaje puede procesarse
  después de una nueva concesión de la misma versión y dejar una copia S fuera del
  directorio. Es una ventana poco probable que no está cubierta.
- Un lector `UNAVAILABLE` no bloquea escrituras ni liberaciones. Si solo estaba aislado,
  puede leer su copia vieja hasta que el dueño detecta que volvió y se la invalida.
- Si el dueño cae, una copia sin cambios se suelta localmente. Con cambios sin guardar,
  `release_region` y `shutdown` siguen informando `NETWORK_ERROR`.
- Si se pierde la respuesta de una concesión, ese tramo queda ocupado mientras el
  solicitante siga activo.
