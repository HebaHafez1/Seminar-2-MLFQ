#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>


typedef struct Process Process;

// Node + Queue linked-list 
typedef struct Node {
    Process *p;
    struct Node *next;  //Node stores a pointer to a Process and the next node.
} Node;

typedef struct {
    Node *head;
    Node *tail;
    int count;
} Queue; //Queue tracks head & tail for O(1) enqueue/dequeue and count for convenience.

static Queue *q_create(void) { //create a queue
    Queue *q = malloc(sizeof(*q));
    if (!q) { perror("malloc"); exit(EXIT_FAILURE); } //chck maloc success
    q->head = q->tail = NULL;
    q->count = 0;
    return q; //initialize fields
}

static void q_enqueue(Queue *q, Process *p) { //Allocate a node, set its payload, append at tail.
    Node *n = malloc(sizeof(*n));
    if (!n) { perror("malloc"); exit(EXIT_FAILURE); }
    n->p = p;
    n->next = NULL;
    if (!q->tail) q->head = q->tail = n;
    else q->tail = q->tail->next = n; //sets the next pointer of old tail and then updates tail to n.
    q->count++;
}

// dequeue but do NOT free Process; return NULL if empty 
static Process *q_dequeue(Queue *q) {
    if (!q->head) return NULL;     // if queue is empty, return nothing
    Node *n = q->head;             // take the first node
    Process *p = n->p;             // get the process stored in that node
    q->head = n->next;             // move the head pointer to the next node
    if (!q->head) q->tail = NULL;  // if queue becomes empty, tail must also be NULL
    q->count--;                    // decrease number of elements
    free(n);                       // free the node (but not the process)
    return p;                      // return the process pointer
}

static bool q_empty(Queue *q) { return q->count == 0; } //helper that returns true if queue has no elements.

// Frees any leftover nodes in the queue and the q struct itself 
static void q_destroy(Queue *q) {
    while (!q_empty(q)) q_dequeue(q);// empty queue first . qempty helper function returns q while the q is not empty remove one element from the front of the q
    free(q);                          // then free the queue struct itself
}
//used at end to clean memory

// process model
static int NEXT_PID = 1;

//defines what the process looks like
typedef struct {
    int ticks_used_in_quantum;
    int full_quanta_used;
} LevelStats;

struct Process {
     int pid;        // unique process ID
    char name;      // process name (like 'A', 'B', 'C')
    int arrival;    // time when process arrives
    int burst;      // total CPU time required
    int remaining;  // remaining CPU time
    int priority;   // current queue level (0=top)
    int total_cpu;  // total CPU time used so far

    // I/O behavior
    int io_every;     // how often process goes for I/O
    int io_dur;       // how long I/O lasts
    int io_remaining; // remaining I/O time
    int next_io_at;   // next CPU time point where I/O occurs

    LevelStats lvl;   // stats per level
};

static Process *make_proc(char name, int arrival, int burst, int io_every, int io_dur) {
    Process *p = calloc(1, sizeof(*p)); // // allocate and zero-initialize
    //declare pointer p and sizeof gives the p size in bytes. 1 allocates space for 1 obj of that size and initializes all bits to 0
    if (!p) { perror("calloc"); exit(EXIT_FAILURE); } // if it fails it returns null
    p->pid = NEXT_PID++;
    p->name = name;
    p->arrival = arrival;
    p->burst = burst;
    p->remaining = burst;
    p->priority = 0;            // start in top queue
    p->total_cpu = 0;
    p->io_every = io_every;
    p->io_dur = io_dur;
    p->io_remaining = 0;
    p->next_io_at = (io_every > 0 ? io_every : -1); // // schedule first I/O if applicable
    p->lvl.ticks_used_in_quantum = 0;
    p->lvl.full_quanta_used = 0;
    return p;
}

// configuration and simulation state

typedef struct {
    int num_levels;
    int *quantum;         // array of quantum per queue
    int max_full_quanta;  // how many full quanta before demotion
    int boost_period;     // every X ticks, boost all processes
} Config;

typedef struct {
    int now;// current simulation time (clock)
    int finished;   // number of completed processes
    int total;      // total processes
} Sim;

//helpers


/* Choose highest non-empty queue and dequeue from it in one call.
   Returns the process or NULL if none ready. If lvl_idx != NULL, sets it. */
static Process *get_next_process(Queue **levels, int L, int *lvl_idx) { //levels points to the first element of an array q
    for (int i = 0; i < L; ++i) { //check top to bottom (starts at low prior q i=0, go down to lowest priority que to find first non empty q )
        if (!q_empty(levels[i])) { //find first non empty queue. tru if the q is not empty. checks if q at level i has any nodes
            if (lvl_idx) *lvl_idx = i; // ig not null store q index there
            return q_dequeue(levels[i]); //return first process from that queue removes node at head at level i
        }
    }
    return NULL; // if all empty
}

// Place process into a target queue (resets per-level counters if priority changes) 
static void place_in_queue(Queue **levels, Process *p, int target_level) {
    if (p->priority != target_level) {
        p->priority = target_level;
        p->lvl.ticks_used_in_quantum = 0;
        p->lvl.full_quanta_used = 0;
    }
    q_enqueue(levels[p->priority], p);
}

// Boost ready processes back to level 0 
static void boost_all_ready(Queue **levels, int L) {
    Queue *tmp = q_create();
    for (int i = 0; i < L; ++i) { //gather all processes 
        while (!q_empty(levels[i])) q_enqueue(tmp, q_dequeue(levels[i]));
    }
    while (!q_empty(tmp)) { //move all to q0
        Process *p = q_dequeue(tmp);
        p->priority = 0;
        p->lvl.ticks_used_in_quantum = 0;
        p->lvl.full_quanta_used = 0;
        q_enqueue(levels[0], p); //put process p into highest lvl q to be picked first nxt
    }
    q_destroy(tmp);
    /* S is not visible here; caller prints a boost message (keeps helper pure) */
}

// Main sim

static void simulate(Config cfg, Process **all, int n) { //cfg holds cnfig vals (levels, quAnum times), array of pointers to all proc, n num f proc
    Queue **levels = malloc(sizeof(*levels) * cfg.num_levels); //array of pointers to qs, malloc mem for levels
    if (!levels) { perror("malloc"); exit(EXIT_FAILURE); }
    for (int i = 0; i < cfg.num_levels; ++i) levels[i] = q_create();

    Sim S = {.now = 0, .finished = 0, .total = n}; //tracks global s
    Process *running = NULL; //current running process
    int slice_used = 0; //ticks used in current quantum

    printf("\n=== MLFQ Simulator (refactor) ===\n");
    printf("Levels: %d | Quanta:", cfg.num_levels);
    for (int i = 0; i < cfg.num_levels; ++i) printf(" Q%d=%d", i, cfg.quantum[i]);
    printf(" | R5 max_full_quanta=%d | R6 boost=%d\n\n", cfg.max_full_quanta, cfg.boost_period);

    while (S.finished < S.total) { //simulation loop
        /* 1) Admit arrivals at this time */
        for (int i = 0; i < n; ++i) {
            Process *p = all[i];
            if (p && p->arrival == S.now && p->remaining > 0) {
                place_in_queue(levels, p, 0); //new processes go to top queue
                printf("[t=%2d] arrive  P%c -> Q0  (burst=%d)\n", S.now, p->name, p->burst);
            }
        }

        /* 2) Advance I/O timers for blocked processes */
        for (int i = 0; i < n; ++i) {
            Process *p = all[i];
            if (p && p->io_remaining > 0) {
                p->io_remaining--;
                if (p->io_remaining == 0 && p->remaining > 0) {
                    place_in_queue(levels, p, p->priority); /* same level after I/O */
                    printf("[t=%2d] I/O-done P%c -> Q%d\n", S.now, p->name, p->priority);
                }
            }
        }

        /* 3) Global boost */
        if (cfg.boost_period > 0 && S.now > 0 && S.now % cfg.boost_period == 0) {
            boost_all_ready(levels, cfg.num_levels);
            printf("[t=%2d] [BOOST] moved all READY jobs to Q0\n", S.now);
        }

        /* 4) Scheduling: if no running, pick highest ready; if preemption needed, preempt */
        int top_level = -1;
        Process *top_proc = get_next_process(levels, cfg.num_levels, &top_level);

        if (!running) {
            if (top_proc) { //start nee process
                running = top_proc;
                slice_used = 0;
                printf("[t=%2d] RUN     P%c @ Q%d (remain=%d, q=%d)\n",
                       S.now, running->name, running->priority, running->remaining,
                       cfg.quantum[running->priority]);
            }
        } else {
            /* If there is a higher-priority ready job (lower index), preempt */
            if (top_proc && top_level < running->priority) {
                place_in_queue(levels, running, running->priority); /* re-enqueue running */
                printf("[t=%2d] PREEMPT P%c -> Q%d\n", S.now, running->name, running->priority);
                running = top_proc; //run highesy priority one
                slice_used = 0;
                printf("[t=%2d] RUN     P%c @ Q%d (remain=%d, q=%d)\n",
                       S.now, running->name, running->priority, running->remaining,
                       cfg.quantum[running->priority]);
            } else {
                /* No preempt: if top_proc exists but not higher priority, put it back */
                if (top_proc) place_in_queue(levels, top_proc, top_proc->priority);
            }
        }

        /* If nothing to run, time advances */
        if (!running) { S.now++; continue; }

        /* 5) Run one tick */
        running->remaining--;
        running->total_cpu++;
        slice_used++;
        running->lvl.ticks_used_in_quantum++;

        printf("          tick -> P%c (remain=%d)\n", running->name, running->remaining);

        S.now++;

        // 5a) Voluntary I/O block (before quantum end) 
        if (running->remaining > 0 && running->io_every > 0 && //if current proc isnt done and does io periodically (not cpu proc)
            running->total_cpu == running->next_io_at) { //process has to do io
            running->io_remaining = running->io_dur; //sets io duration
            running->next_io_at += running->io_every; //schedules next time process will run
            printf("[t=%2d] I/O     P%c blocks for %d\n", S.now, running->name, running->io_dur);
            running = NULL; //cpu idle bc proc stops
            continue;
        }

        // 5b) Finished? 
        if (running->remaining == 0) { //if no cpu time left
            printf("[t=%2d] FINISH  P%c (pid=%d)\n", S.now, running->name, running->pid);
            S.finished++; //increment the pid
            running = NULL;
            continue;
        }

        // 5c) Quantum expired? (RR rotate + R5 demotion) 
        int qlen = cfg.quantum[running->priority];
        if (slice_used == qlen) { //if process used all quantum/time
            running->lvl.full_quanta_used++; //countthat the process used up a full quant at its level
            bool should_demote = running->lvl.full_quanta_used >= cfg.max_full_quanta &&
                                 running->priority + 1 < cfg.num_levels; //decide demotion if used 2 many full quanta and its not already at the lowest level
            if (should_demote) { //if yes
                running->priority++; //run(current prcoess)
                running->lvl.ticks_used_in_quantum = 0;
                running->lvl.full_quanta_used = 0;
                printf("[t=%2d] DEMOTE  P%c -> Q%d (remain=%d)\n",
                       S.now, running->name, running->priority, running->remaining);
            }
            place_in_queue(levels, running, running->priority); //put prcoess back in ready queue of its current/new priortiy lvl
            running = NULL; //cpu free for next scheduler cycle
        }
        //else keep running next tick (unless preempted) 
    }

    printf("\n=== DONE at t=%d ===\n", S.now);

    //clearn
    for (int i = 0; i < cfg.num_levels; ++i) q_destroy(levels[i]);
    free(levels);
}

//input validator to make sure ints are valid

static int read_int(const char *prompt, int minv, int maxv) { //string, min max vali
    int x; 
    for (;;) { //loop 4ever
        printf("%s", prompt);
        if (scanf("%d", &x) == 1 && x >= minv && x <= maxv) return x; //reads input, returns 1 if success
        printf("  Invalid. Enter %d..%d\n", minv, maxv);
        while (getchar() != '\n'); //flushes the loop to make sure loop can end. reads and discards leftover chars till newline
    }
}

// main: read config & processes, run simulator
//reads user input
int main(void) {
    int num_levels = read_int("How many Queues (priority levels) (2..6)? ", 2, 6);
    int *quanta = malloc(sizeof(*quanta) * num_levels);
    if (!quanta) { perror("malloc"); exit(EXIT_FAILURE); }
    for (int i = 0; i < num_levels; ++i) {
        char buf[64];
        snprintf(buf, sizeof(buf), "Quantum (time slice) for Q%d (1..20): ", i);
        quanta[i] = read_int(buf, 1, 20); //char buffer to temp store input 
    }
    int max_full_quanta = read_int("Max FULL quanta before demotion (R5, 1..5): ", 1, 5);
    int boost_period = read_int("Global boost period in ticks (R6, 0=disable, 5..200): ", 0, 200);

    int n = read_int("How many processes (1..26)? ", 1, 26);
    Process **all = malloc(sizeof(*all) * n);
    if (!all) { perror("malloc"); exit(EXIT_FAILURE); }

    printf("\nEnter each process as:\n  name arrival burst [io_every io_duration]\n");
    for (int i = 0; i < n; ++i) {
        char name = 0;
        int arrival = 0, burst = 0, io_every = 0, io_dur = 0;
        printf("  P%d> ", i + 1);
        /* Use scanf with leading space to skip whitespace/newlines */
        int cnt = scanf(" %c %d %d", &name, &arrival, &burst);
        if (cnt < 3) { fprintf(stderr, "Bad input. Exiting.\n"); return 1; }
        /* Try to read optional IO pair on same line */
        int c = getchar();
        if (c != '\n' && c != EOF) {
            ungetc(c, stdin);
            if (scanf("%d %d", &io_every, &io_dur) != 2) { io_every = io_dur = 0; }
            while ((c = getchar()) != '\n' && c != EOF) { /* flush rest */ }
        }
        all[i] = make_proc(name, arrival, burst, io_every, io_dur);
    }

    Config cfg = { .num_levels = num_levels, .quantum = quanta,
                   .max_full_quanta = max_full_quanta, .boost_period = boost_period };

    simulate(cfg, all, n);

    // cleanup process structs and config arrays
    for (int i = 0; i < n; ++i) free(all[i]);
    free(all);
    free(quanta);
    return 0;
}
