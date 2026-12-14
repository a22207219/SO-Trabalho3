#ifndef SCHEDULER_H
#define SCHEDULER_H
#include "queue.h"
#define TIME_SLICE_MS 500
#define MLFQ_LEVELS 3
#define AGING_MS 3000

typedef enum { ALG_FIFO, ALG_RR, ALG_MLFQ } sched_algo_en;
int set_sched_algo(const char *name);
const char *get_sched_algo_str(void);
pcb_t *scheduler_take(queue_t *rq, uint32_t now);
uint32_t scheduler_quantum(const pcb_t *task);
int scheduler_preempt(queue_t *rq, pcb_t *task, uint32_t used, uint32_t now);
void finish_burst(uint32_t now, queue_t *cq, pcb_t *task);
#endif
