# Sistemas Operativos 2026/27 — Trabalho Prático 3

**Carlos Centeio — a22207219**

Simulador concorrente em C, com POSIX threads, CMake e Docker. A aplicação e o simulador comunicam por um socket UNIX (`/tmp/scheduler.sock`). Executar ambos no mesmo contentor.

## CLion + Docker (Windows)

1. Extrair o ZIP, abrir o Docker Desktop e confirmar que utiliza contentores Linux.
2. No CLion, selecionar **File > Open** e abrir a pasta que contém `CMakeLists.txt`.
3. Abrir **View > Tool Windows > Terminal** (PowerShell) na raiz do projeto. Se o terminal do CLion não abrir, utilizar o PowerShell do Windows:

```powershell
cd "C:\Users\junio\Downloads\SO2026_T3_Carlos_Centeio\SO2026-T3"
```

Ajustar a pasta se necessário. Se a imagem ainda não estiver criada, executar docker compose build; depois iniciar o contentor:

```powershell
docker compose build
docker compose run --rm ossim
```

4. Agora, dentro do terminal Linux do contentor (prompt `root@...`):

```bash
cmake -S . -B build -G Ninja
cmake --build build
bash test.sh
```

Os logs são guardados na pasta `logs/` da pasta original no Windows. O volume Docker `ossim-build` contém os binários Linux; não é necessário compilar com MinGW. `exit` sai do contentor. Para alterar a imagem: `docker compose build`.

### Toolchain Docker do CLion (opcional, para editor/compilação/debug)

- Em Settings > Build, Execution, Deployment > Toolchains, adicionar Docker e escolher a ligação ao Docker Desktop e a imagem `ossim-t3:latest` (criada acima).
- Em Settings > Build, Execution, Deployment > CMake, criar um perfil Debug com essa toolchain. Usar diretoria `cmake-build-docker` e Ninja.
- Para correr simultaneamente o servidor e aplicações, usar os comandos Compose anteriores; configurações Run independentes podem criar contentores separados, nos quais o socket UNIX não é partilhado.
- Referência: https://www.jetbrains.com/help/clion/clion-toolchains-in-docker.html

## Execução em Linux sem Docker

```bash
cmake -S . -B build
cmake --build build
bash test.sh
```

## Argumentos

| Parâmetro | Valores |
|---|---|
| `--cores` | 1 a 128 (omissão 1) |
| `--sched` | FIFO, RR, MLFQ (omissão FIFO) |
| `--vm` | FIFO, RANDOM, LRU, NRU, CLOCK (omissão FIFO) |
| `--vpages` | páginas virtuais por processo (omissão 16) |
| `--pframes` | frames físicas globais (omissão 10) |
| `--threshold` | mínimo de frames livres antes de um fault (omissão 3; 0 a pframes; zero ainda garante uma frame num fault) |
| `--scen` | caminho de CSV (opção do script run.sh, repetir para lançar aplicações em paralelo) |

## Cenários e demonstração — ordem para a defesa

### 1. Testes automáticos

```bash
bash test.sh
```

São 25 testes: 15 combinações de escalonamento/memória, 3 de escalonamento, 5 de escolha de vítima e 2 de paralelismo.

### 2. Comparar um CORE com dois COREs

```bash
bash run.sh --cores 1 --scen cenarios/paralelo.csv --scen cenarios/paralelo.csv
grep -E 'DISPATCH|DONE' "$(ls -td logs/*/ | head -1)ossim.log"
```

```bash
bash run.sh --cores 2 --scen cenarios/paralelo.csv --scen cenarios/paralelo.csv
grep -E 'DISPATCH|DONE' "$(ls -td logs/*/ | head -1)ossim.log"
grep 'started thread=' "$(ls -td logs/*/ | head -1)ossim.log"
```

Resultados no Docker em 18/12/2026: último DONE aos 1652 ms com um CORE e 844 ms com dois COREs. Com dois COREs, ambos os processos começaram aos 33 ms no teste. Há duas core_worker, uma command_worker, uma block_worker e ainda a main.

### 3. Escalonamento FIFO, RR e MLFQ

```bash
bash run.sh --cores 1 --sched FIFO --vm FIFO --scen cenarios/cpu_longo.csv --scen cenarios/interativo.csv
grep -E 'DISPATCH|PREEMPT|DONE' "$(ls -td logs/*/ | head -1)ossim.log"
```

```bash
bash run.sh --cores 1 --sched RR --vm FIFO --scen cenarios/cpu_longo.csv --scen cenarios/interativo.csv
grep -E 'DISPATCH|PREEMPT|DONE' "$(ls -td logs/*/ | head -1)ossim.log"
```

```bash
bash run.sh --cores 1 --sched MLFQ --vm FIFO --scen cenarios/cpu_longo.csv --scen cenarios/interativo.csv
grep -E 'DISPATCH|PREEMPT|DONE' "$(ls -td logs/*/ | head -1)ossim.log"
```

FIFO: não preemptivo. RR: 500 ms e regresso à READY. MLFQ: níveis 0/1/2, quantuns 250/500/1000 ms, despromoção e aging de 3000 ms. No teste MLFQ, um burst de 300 ms foi dividido em 250 ms no nível 0 e 50 ms no nível 1.

### 4. Memória virtual — FIFO, RANDOM, LRU e CLOCK

```bash
for vm in FIFO RANDOM LRU CLOCK; do
  bash run.sh --cores 1 --vm "$vm" --pframes 3 --threshold 1 --scen cenarios/memoria.csv
  grep -m1 EVICT "$(ls -td logs/*/ | head -1)ossim.log"
done
```

Para ver todas as substituições LRU:

```bash
bash run.sh --cores 1 --vm LRU --pframes 3 --threshold 1 --scen cenarios/memoria.csv
grep EVICT "$(ls -td logs/*/ | head -1)ossim.log"
```

No teste LRU: 12 acessos, 11 faults, 1 hit, 2 swap-in, 1 swap-out (fault-rate 0.917).

### 5. NRU e bloqueio

```bash
bash run.sh --cores 1 --vm NRU --pframes 3 --threshold 1 --scen cenarios/nru.csv
cat "$(ls -td logs/*/ | head -1)ossim.log"
```

O NRU escolhe a classe mais baixa, calculada por 2*R+D (0 a 3). Limpa periodicamente R após 1000 ms, no acesso seguinte. Neste cenário há um BLOCK de 1100 ms; a página 2 (R=0,D=0) é a primeira vítima. A página 3 é depois expulsa dirty e recuperada de swap. Resultado: 7 acessos, 6 faults, 1 swap-in, 1 swap-out.

### 6. Combinações adicionais e número de núcleos

```bash
bash run.sh --cores 2 --sched RR --vm CLOCK --pframes 3 --threshold 1 --scen cenarios/cpu_longo.csv --scen cenarios/interativo.csv
bash run.sh --cores 4 --sched MLFQ --vm LRU --scen cenarios/cpu_longo.csv --scen cenarios/interativo.csv
```

### 7. Mostrar os CSV

```bash
cat cenarios/cpu_longo.csv
cat cenarios/interativo.csv
cat cenarios/memoria.csv
cat cenarios/nru.csv
cat cenarios/paralelo.csv
```

Formato: CPU (ms), bloqueio (ms), nice, lista de páginas. Positivo = leitura, negativo = escrita. Nice não é usado no TP3.

`memoria.csv`: com 3 frames e threshold 1, acessos 1,-2,3,1,4. Ao pedir 4, FIFO e CLOCK escolhem 1; LRU escolhe 2; RANDOM escolhe uma das três frames. NRU tem cenário próprio: após 1100 ms de bloqueio, as páginas 1 e 3 estão dirty e a 2 limpa; ao pedir 4, a classe mínima é a da página 2.

`cpu_longo.csv`: burst de 1300 ms; RR divide em 500+500+300 ms. MLFQ usa níveis 0/1/2 com 250/500/1000 ms, despromoção ao consumir o quantum, preempção por prioridade superior e aging após 3000 ms de espera. Novo burst inicia no nível 0. `nice` é ignorado conforme FORMATO_CSV.md para o trabalho 3. As páginas de um burst são acedidas só na primeira atribuição, não em cada retoma.

`interativo.csv`: alterna bursts curtos e bloqueios. `rapido.csv`: teste combinado de hits, faults, bloqueios e substituição. `paralelo.csv`: 800 ms, repetir para comparar núcleos. `basico.csv`: cenário original; página 0 alterada para 13, respeitando a numeração 1..vpages indicada no formato oficial.

## Logs — consultar a última execução

```bash
cat "$(ls -td logs/*/ | head -1)ossim.log"
grep -E 'DISPATCH|PREEMPT|DONE' "$(ls -td logs/*/ | head -1)ossim.log"
grep -E 'HIT|FAULT|EVICT' "$(ls -td logs/*/ | head -1)ossim.log"
grep 'started thread=' "$(ls -td logs/*/ | head -1)ossim.log"
```

Estes comandos consultam o log mais recente. Executar logo após a simulação pretendida. Os PIDs, tempos e ordem de chegada podem variar.


- `[core_worker]`, `[command_worker]`, `[block_worker]`: criação e encerramento de threads.
- `DISPATCH`, `PREEMPT`, `DONE`: decisões do escalonamento (CORE, PID, tempo, nível).
- `READY`, `BLOCK`, `BLOCK_DONE`: receção de pedidos e conclusão de E/S.
- `HIT`, `FAULT`, `EVICT`, `second chance`, `victim class`: decisões de memória.
- `stats`: estatísticas acumuladas da simulação.

## Sincronização

`queue_mutex` protege as três filas e o estado de encerramento. `vm_mutex` protege tabelas de páginas e frames, swap, referências e estatísticas. `ready_cond` e `blocked_cond` suspendem as threads enquanto as filas estão vazias. O core liberta os mutexes durante a simulação de CPU. A única aquisição aninhada é filas -> memória, no processamento da desconexão. `sigwait` no main permite encerrar as threads, acordá-las e fazer join antes de libertar recursos.

## Localizar o código na defesa (Ctrl + F no CLion)

| Ficheiro | Pesquisa | Finalidade |
|---|---|---|
| ossim.c | pthread_create / pthread_join | Criação e encerramento de threads |
| ossim.c | core_worker / command_worker / block_worker | Execução, receção de pedidos e bloqueios |
| ossim.c | queue_mutex / vm_mutex | Exclusão mútua |
| ossim.c | pthread_cond_wait / pthread_cond_signal / pthread_cond_broadcast | Esperar e acordar threads |
| ossim.c | handle_pages | Tratamento de páginas do burst |
| scheduler.c | scheduler_take / scheduler_preempt / scheduler_quantum | Seleção, preempção e quantum |
| scheduler.h | TIME_SLICE_MS / AGING_MS | Alterar quantum RR e período de aging |
| virtmem.c | evict / page_request / page_eviction | Escolha de vítima e tratamento hit/fault |
| queue.c | check_new_commands / check_blocked_queue | Tratamento de pedidos e bloqueios |

- Mutex protege uma região crítica e evita race conditions; variável de condição permite esperar por trabalho sem manter o mutex adquirido.
- O while em pthread_cond_wait volta a testar se a fila contém trabalho depois de acordar.
- O core larga o mutex durante a simulação de CPU para não impedir os outros trabalhadores.
- O main aguarda SIGINT/SIGTERM, sinaliza o encerramento, acorda os trabalhadores e faz pthread_join antes de libertar recursos.
- HIT = página presente; FAULT = página não presente; R = referenciada; D = modificada. Swap-out guarda páginas dirty; swap-in recupera páginas do swap simulado. No TP3, uma página nova lida começa limpa; uma escrita marca dirty.

## Entrega

O relatório identifica o autor e descreve a solução. Repositório GitHub: https://github.com/a22207219/SO-Trabalho3. A pasta `evidencias/` contém resultados dos testes em Linux. A execução no Docker Desktop foi confirmada em 14/12/2026 e novamente em 18/12/2026, com 25/25 testes aprovados nas execuções realizadas.

`cmake --build build --target archive` gera `build/entrega.zip` com código, cenários, Docker e relatório. O ZIP principal entregue inclui também as evidências de teste.
