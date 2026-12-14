#include <stdio.h>
#include <unistd.h>
#include <string.h>
#include <signal.h>
#include <stdlib.h>
#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdint.h>
#include <time.h>
#include "scheduler.h"
#include "virtmem.h"
#include "msg.h"
#include "queue.h"

static int running = 1;  // protegido por queue_mutex
static pthread_mutex_t queue_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t vm_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ready_cond = PTHREAD_COND_INITIALIZER;
static pthread_cond_t blocked_cond = PTHREAD_COND_INITIALIZER;
static queue_t command_queue, ready_queue, blocked_queue;
static frame_table_t *frames;
static swap_hash_t swap;
static int server_fd, vpages = 16, pframes = 10, threshold = 3, cores = 1;

static void sleep_ms(uint32_t ms) {
    struct timespec t = {ms / 1000, (long)(ms % 1000) * 1000000};
    while (nanosleep(&t, &t) < 0 && errno == EINTR) {}
}

static int number(const char *s, int min, int max, int *out) {
    char *end; errno = 0;
    long n = strtol(s, &end, 10);
    if (errno || end == s || *end || n < min || n > max) return -1;
    *out = (int)n; return 0;
}
static int parse_args(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        const char *opt = argv[i];
        if (!strcmp(opt, "--help")) {
            puts("ossim --cores N --sched FIFO|RR|MLFQ --vm FIFO|RANDOM|LRU|NRU|CLOCK --vpages N --pframes N --threshold N");
            return 1;
        }
        if (++i >= argc) return -1;
        const char *val = argv[i];
        int r;
        if (!strcmp(opt, "--cores")) r = number(val, 1, 128, &cores);
        else if (!strcmp(opt, "--vpages")) r = number(val, 1, 1000000, &vpages);
        else if (!strcmp(opt, "--pframes")) r = number(val, 1, 1000000, &pframes);
        else if (!strcmp(opt, "--threshold")) r = number(val, 0, 1000000, &threshold);
        else if (!strcmp(opt, "--sched")) r = set_sched_algo(val);
        else if (!strcmp(opt, "--vm")) r = set_eviction_algo(val);
        else r = -1;
        if (r < 0) { fprintf(stderr, "Invalid option: %s %s\n", opt, val); return -1; }
    }
    if (threshold > pframes) { fprintf(stderr, "threshold must be <= pframes\n"); return -1; }
    return 0;
}

/* Acesso atomico a memoria: escolher vitima, carregar e atualizar PTE. */
static void handle_pages(pcb_t *task) {
    pthread_mutex_lock(&vm_mutex);
    for (uint32_t i = 0; i < task->requested_pages.count; i++) {
        int64_t raw = task->requested_pages.ids[i];
        int64_t vpn = raw < 0 ? -raw : raw;
        if (vpn < 1 || vpn > task->page_table.nvalid) {
            printf("[VM] PID=%d invalid VPN=%lld\n", task->pid, (long long)vpn);
            continue;
        }
        pte_t *p = find_page(&task->page_table, (int)vpn);
        if (page_eviction(frames, &swap, p->present ? 0 : (threshold > 0 ? threshold : 1)) < 0) continue;
        p = page_request(task, frames, &swap, (int)vpn);
        if (!p) continue;
        p->present = p->referenced = 1;
        p->last_accessed = now_ms();
        if (raw < 0) p->dirty = 1;
    }
    pthread_mutex_unlock(&vm_mutex);
}

static void *core_worker(void *arg) {
    int core = *(int *)arg;
    printf("[core_worker] CORE=%d started thread=%lu\n", core, (unsigned long)pthread_self());
    pthread_mutex_lock(&queue_mutex);
    while (running) {
        while (running && !ready_queue.head) pthread_cond_wait(&ready_cond, &queue_mutex);
        if (!running) break;
        pcb_t *task = scheduler_take(&ready_queue, now_ms());
        task->slice_start_ms = now_ms();
        printf("[CORE %d] t=%u DISPATCH PID=%d remaining=%u level=%d quantum=%u\n",
               core, now_ms(), task->pid, task->time_ms - task->ellapsed_time_ms,
               task->priority, scheduler_quantum(task));
        pthread_mutex_unlock(&queue_mutex);
        if (!task->pages_served) { handle_pages(task); task->pages_served = 1; }
        pthread_mutex_lock(&queue_mutex);
        while (running) {
            uint32_t remaining = task->time_ms - task->ellapsed_time_ms;
            if (!remaining) {
                printf("[CORE %d] t=%u DONE PID=%d cpu=%u\n", core, now_ms(), task->pid, task->ellapsed_time_ms);
                finish_burst(now_ms(), &command_queue, task);
                task = NULL;
                break;
            }
            uint32_t tick = remaining < TICKS_MS ? remaining : TICKS_MS;
            pthread_mutex_unlock(&queue_mutex);
            sleep_ms(tick); // cada CORE simula CPU sem manter locks
            pthread_mutex_lock(&queue_mutex);
            task->ellapsed_time_ms += tick;
            if (!running) break;
            if (task->ellapsed_time_ms < task->time_ms && scheduler_preempt(&ready_queue, task, tick, now_ms())) {
                printf("[CORE %d] t=%u PREEMPT PID=%d remaining=%u new_level=%d\n", core, now_ms(), task->pid,
                       task->time_ms - task->ellapsed_time_ms, task->priority);
                task->ready_since_ms = now_ms();
                enqueue_pcb(&ready_queue, task);
                pthread_cond_signal(&ready_cond);
                task = NULL;
                break;
            }
        }
        if (task) enqueue_pcb(&command_queue, task); // encerramento: recolher PCB ativo
    }
    pthread_mutex_unlock(&queue_mutex);
    printf("[core_worker] CORE=%d stopped\n", core);
    return NULL;
}

static void *command_worker(void *arg) {
    printf("[command_worker] started thread=%lu\n", (unsigned long)pthread_self());
    for (;;) {
        pthread_mutex_lock(&queue_mutex);
        if (!running) { pthread_mutex_unlock(&queue_mutex); break; }
        check_new_commands(&command_queue, &blocked_queue, &ready_queue, server_fd, now_ms(), frames, &swap, vpages, &vm_mutex);
        if (ready_queue.head) pthread_cond_broadcast(&ready_cond);
        if (blocked_queue.head) pthread_cond_signal(&blocked_cond);
        pthread_mutex_unlock(&queue_mutex);
        sleep_ms(TICKS_MS); // sockets nao bloqueantes: sondagem a cada tick
    }
    puts("[command_worker] stopped");
    return NULL;
}

static void *block_worker(void *arg) {
    printf("[block_worker] started thread=%lu\n", (unsigned long)pthread_self());
    pthread_mutex_lock(&queue_mutex);
    while (running) {
        while (running && !blocked_queue.head) pthread_cond_wait(&blocked_cond, &queue_mutex);
        if (!running) break;
        check_blocked_queue(&blocked_queue, &command_queue, now_ms());
        pthread_mutex_unlock(&queue_mutex);
        sleep_ms(TICKS_MS);
        pthread_mutex_lock(&queue_mutex);
    }
    pthread_mutex_unlock(&queue_mutex);
    puts("[block_worker] stopped");
    return NULL;
}

static void drain(queue_t *q) {
    pcb_t *p;
    while ((p = dequeue_pcb(q))) {
        if (p->pid > 0) free_pages(frames, &swap, p);
        close(p->sockfd); free(p->page_table.ptes); free(p);
    }
}

int main(int argc, char **argv) {
    int r = parse_args(argc, argv);
    if (r) return r > 0 ? EXIT_SUCCESS : EXIT_FAILURE;
    setvbuf(stdout, NULL, _IOLBF, 0);
    sigset_t signals;
    sigemptyset(&signals); sigaddset(&signals, SIGINT); sigaddset(&signals, SIGTERM);
    pthread_sigmask(SIG_BLOCK, &signals, NULL); // workers herdam mascara; main usa sigwait
    printf("OSSIM: scheduler=%s eviction=%s cores=%d vpages=%d pframes=%d threshold=%d\n",
           get_sched_algo_str(), get_eviction_algo_str(), cores, vpages, pframes, threshold);
    frames = create_frame_table(pframes);
    if (!frames) return EXIT_FAILURE;
    server_fd = setup_server_socket(SOCKET_PATH);
    if (server_fd < 0) return EXIT_FAILURE;
    reset_time();
    pthread_t workers[128], command, block;
    int ids[128], made = 0, cmd_ok = 0, block_ok = 0;
    if (pthread_create(&command, NULL, command_worker, NULL) == 0) cmd_ok = 1;
    if (cmd_ok && pthread_create(&block, NULL, block_worker, NULL) == 0) block_ok = 1;
    if (block_ok) for (int i = 0; i < cores; i++) {
        ids[i] = i;
        if (pthread_create(&workers[i], NULL, core_worker, &ids[i]) != 0) break;
        made++;
    }
    int success = cmd_ok && block_ok && made == cores;
    if (success) {
        printf("[main] ready: %d worker threads; socket=%s\n", cores + 2, SOCKET_PATH);
        int sig; sigwait(&signals, &sig);
        printf("[main] signal=%d shutdown\n", sig);
    } else fprintf(stderr, "Failed to create workers\n");
    pthread_mutex_lock(&queue_mutex);
    running = 0;
    pthread_cond_broadcast(&ready_cond); pthread_cond_broadcast(&blocked_cond);
    pthread_mutex_unlock(&queue_mutex);
    if (cmd_ok) pthread_join(command, NULL);
    if (block_ok) pthread_join(block, NULL);
    for (int i = 0; i < made; i++) pthread_join(workers[i], NULL);
    drain(&ready_queue); drain(&blocked_queue); drain(&command_queue);
    close(server_fd); unlink(SOCKET_PATH);
    destroy_swap(&swap);
    free(frames->frames); free(frames->free_stack.ids); free(frames->eviction_order.ids); free(frames);
    pthread_cond_destroy(&ready_cond); pthread_cond_destroy(&blocked_cond);
    pthread_mutex_destroy(&queue_mutex); pthread_mutex_destroy(&vm_mutex);
    puts("[main] Shutdown complete.");
    return success ? EXIT_SUCCESS : EXIT_FAILURE;
}
