#include "scheduler.h"
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>
#include <unistd.h>
#include <limits.h>

static const char *names[] = {"FIFO", "RR", "MLFQ"};
static sched_algo_en algo = ALG_FIFO;

int set_sched_algo(const char *name) {
    for (int i = 0; i < 3; i++) if (!strcasecmp(name, names[i])) {
        algo = (sched_algo_en)i;
        return i;
    }
    return -1;
}
const char *get_sched_algo_str(void) { return names[algo]; }

/* Uma fila fisica, tres niveis logicos: FIFO dentro de cada nivel. */
static void age(queue_t *rq, uint32_t now) {
    for (queue_elem_t *e = rq->head; e; e = e->next) {
        pcb_t *p = e->pcb;
        if (p->priority > 0 && now - p->ready_since_ms >= AGING_MS) {
            p->priority = 0;
            p->quantum_used = 0;
            p->ready_since_ms = now;
            printf("[MLFQ] PID=%d aging -> nivel=0\n", p->pid);
        }
    }
}

pcb_t *scheduler_take(queue_t *rq, uint32_t now) {
    if (algo != ALG_MLFQ) return dequeue_pcb(rq);
    age(rq, now);
    queue_elem_t *best = rq->head;
    for (queue_elem_t *e = rq->head; e; e = e->next)
        if (e->pcb->priority < best->pcb->priority) best = e;
    if (!best) return NULL;
    pcb_t *p = best->pcb;
    remove_queue_elem(rq, best);
    free(best);
    return p;
}

uint32_t scheduler_quantum(const pcb_t *task) {
    if (algo == ALG_FIFO) return UINT32_MAX;
    if (algo == ALG_RR) return TIME_SLICE_MS;
    return 250u << task->priority;
}

/* Chamado com o mutex das filas adquirido. */
int scheduler_preempt(queue_t *rq, pcb_t *task, uint32_t used, uint32_t now) {
    if (algo == ALG_FIFO) return 0;
    task->quantum_used += used;
    if (task->quantum_used >= scheduler_quantum(task)) {
        if (algo == ALG_MLFQ && task->priority < MLFQ_LEVELS - 1) task->priority++;
        task->quantum_used = 0;
        return 1;
    }
    if (algo == ALG_MLFQ) {
        age(rq, now);
        for (queue_elem_t *e = rq->head; e; e = e->next)
            if (e->pcb->priority < task->priority) return 1;
    }
    return 0;
}

void finish_burst(uint32_t now, queue_t *cq, pcb_t *task) {
    msg_t msg = {.pid = task->pid, .request = PROCESS_REQUEST_DONE, .time_ms = now};
    if (send_msg(task->sockfd, &msg) < 0) perror("DONE");
    task->status = TASK_COMMAND;
    enqueue_pcb(cq, task);
}
