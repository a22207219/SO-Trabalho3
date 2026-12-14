# Sistemas Operativos 2026/27 — Trabalho Prático 3

**Carlos Centeio — a22207219**

Simulador concorrente em C, com POSIX threads, CMake e Docker. A aplicação e o simulador comunicam por um socket UNIX (`/tmp/scheduler.sock`). Executar ambos no mesmo contentor.

## CLion + Docker (Windows)

1. Extrair o ZIP, abrir o Docker Desktop e confirmar que utiliza contentores Linux.
2. No CLion, selecionar **File > Open** e abrir a pasta que contém `CMakeLists.txt`.
3. Abrir **View > Tool Windows > Terminal** (PowerShell) na raiz do projeto e executar:

```powershell
docker compose build
docker compose run --rm ossim
```

4. Agora, dentro do terminal Linux do contentor (prompt `root@...`):

```bash
cmake -S . -B build -G Ninja
cmake --build build
bash run.sh --cores 2 --sched RR --vm CLOCK --pframes 3 --threshold 1 --scen cenarios/cpu_longo.csv --scen cenarios/interativo.csv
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

## Cenários e demonstração

```bash
# FIFO, RR, MLFQ: trocar o escalonador, usar 1 core para observar a ordem.
bash run.sh --cores 1 --sched MLFQ --vm FIFO --scen cenarios/cpu_longo.csv --scen cenarios/interativo.csv
# FIFO, LRU, RANDOM e CLOCK: trocar a política de memória.
bash run.sh --cores 1 --vm LRU --pframes 3 --threshold 1 --scen cenarios/memoria.csv
# NRU: reset de R e escolha da classe mais baixa.
bash run.sh --cores 1 --vm NRU --pframes 3 --threshold 1 --scen cenarios/nru.csv
# Comparar 1 e 2 cores (dois bursts de 800 ms):
bash run.sh --cores 2 --scen cenarios/paralelo.csv --scen cenarios/paralelo.csv
# Todas as 15 combinações + testes específicos:
bash test.sh
```

`memoria.csv`: com 3 frames e threshold 1, acessos 1,-2,3,1,4. Ao pedir 4, FIFO e CLOCK escolhem 1; LRU escolhe 2; RANDOM escolhe uma das três frames. NRU tem cenário próprio: após 1100 ms de bloqueio, as páginas 1 e 3 estão dirty e a 2 limpa; ao pedir 4, a classe mínima é a da página 2.

`cpu_longo.csv`: burst de 1300 ms; RR divide em 500+500+300 ms. MLFQ usa níveis 0/1/2 com 250/500/1000 ms, despromoção ao consumir o quantum, preempção por prioridade superior e aging após 3000 ms de espera. Novo burst inicia no nível 0. `nice` é ignorado conforme FORMATO_CSV.md para o trabalho 3. As páginas de um burst são acedidas só na primeira atribuição, não em cada retoma.

`interativo.csv`: alterna bursts curtos e bloqueios. `rapido.csv`: teste combinado de hits, faults, bloqueios e substituição. `paralelo.csv`: 800 ms, repetir para comparar núcleos. `basico.csv`: cenário original; página 0 alterada para 13, respeitando a numeração 1..vpages indicada no formato oficial.

## Logs

- `[core_worker]`, `[command_worker]`, `[block_worker]`: criação e encerramento de threads.
- `DISPATCH`, `PREEMPT`, `DONE`: decisões do escalonamento (CORE, PID, tempo, nível).
- `READY`, `BLOCK`, `BLOCK_DONE`: receção de pedidos e conclusão de E/S.
- `HIT`, `FAULT`, `EVICT`, `second chance`, `victim class`: decisões de memória.
- `stats`: estatísticas acumuladas da simulação.

## Sincronização

`queue_mutex` protege as três filas e o estado de encerramento. `vm_mutex` protege tabelas de páginas e frames, swap, referências e estatísticas. `ready_cond` e `blocked_cond` suspendem as threads enquanto as filas estão vazias. O core liberta os mutexes durante a simulação de CPU. A única aquisição aninhada é filas -> memória, no processamento da desconexão. `sigwait` no main permite encerrar as threads, acordá-las e fazer join antes de libertar recursos.

## Entrega

O relatório identifica o autor e descreve a solução. Repositório GitHub: https://github.com/a22207219/SO-Trabalho3. A pasta `evidencias/` contém resultados dos testes em Linux. A execução no Docker Desktop foi confirmada em 14/12/2026, com 25/25 testes aprovados.

`cmake --build build --target archive` gera `build/entrega.zip` com código, cenários, Docker e relatório. O ZIP principal entregue inclui também as evidências de teste.
