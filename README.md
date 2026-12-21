# TP3 — Simulador concorrente

Sistemas Operativos 2026/27 · Carlos Centeio (a22207219)  
[Relatório](Relatorio.pdf) · [Repositório](https://github.com/a22207219/SO-Trabalho3)

O simulador executa várias aplicações em simultâneo. O número de núcleos, o escalonamento e a política de substituição de páginas são definidos na linha de comandos.

## Compilação e testes

Em Windows, Linux ou macOS, abrir o terminal na pasta que contém `compose.yaml` e `Dockerfile`. É necessário ter o Docker a funcionar com contentores Linux e Docker Compose.

```sh
docker compose build
docker compose run --rm ossim
```

Dentro do contentor, em `/workspace`, executar os comandos seguintes.

```bash
cmake -S . -B build -G Ninja
cmake --build build
bash test.sh
```

O script executa 25 testes. Verifica as 15 combinações de escalonamento e memória, os três escalonadores, as cinco políticas de substituição e o paralelismo com um e dois núcleos.

## Execução

O script `run.sh` lança uma aplicação por cada argumento `--scen`. Os exemplos seguintes são executados no mesmo contentor.

| Opção | Valores |
|---|---|
| `--cores` | Número de núcleos, de 1 a 128 |
| `--sched` | FIFO, RR ou MLFQ |
| `--vm` | FIFO, RANDOM, LRU, NRU ou CLOCK |
| `--scen` | Caminho para um [ficheiro CSV](FORMATO_CSV.md) |

### Escalonamento e memória virtual

O primeiro exemplo combina uma aplicação com períodos longos de CPU e outra com bloqueios frequentes. O segundo usa três frames físicas para provocar substituições de páginas.

```bash
bash run.sh --cores 1 --sched MLFQ --vm FIFO --scen cenarios/cpu_longo.csv --scen cenarios/interativo.csv
bash run.sh --cores 1 --sched RR --vm LRU --pframes 3 --threshold 1 --scen cenarios/memoria.csv
```

### Paralelismo

Cada aplicação de `paralelo.csv` pede 800 ms de CPU. Com um núcleo, a segunda espera pela primeira. Com dois núcleos, os períodos de execução sobrepõem-se.

```bash
bash run.sh --cores 1 --scen cenarios/paralelo.csv --scen cenarios/paralelo.csv
bash run.sh --cores 2 --scen cenarios/paralelo.csv --scen cenarios/paralelo.csv
```

## Threads e sincronização

Em `ossim.c`, a função `main` cria uma thread `core_worker` por núcleo, uma `command_worker` para receber pedidos e uma `block_worker` para tratar o fim dos bloqueios.

O mutex `queue_mutex` protege as filas e o `vm_mutex` protege a memória virtual. As variáveis de condição `ready_cond` e `blocked_cond` permitem esperar por trabalho quando as filas estão vazias. Cada núcleo liberta o mutex das filas enquanto simula o tempo de CPU, permitindo que os restantes avancem em paralelo.

## Registos

O ficheiro `ossim.log` de cada execução fica na pasta indicada por `run.sh`. Para consultar a última simulação, executar no contentor.

```bash
log="$(ls -td logs/*/ | head -1)ossim.log"
grep 'started thread=' "$log"
grep -E 'DISPATCH|PREEMPT|DONE' "$log"
grep -E 'HIT|FAULT|EVICT' "$log"
```

No exemplo com dois núcleos, o registo mostra quatro threads de trabalho e identifica o núcleo e o PID de cada processo em execução.
