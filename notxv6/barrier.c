#include <stdlib.h>
#include <unistd.h>
#include <stdio.h>
#include <assert.h>
#include <pthread.h>

static int nthread = 1;
static int round = 0;

struct barrier {
  pthread_mutex_t barrier_mutex;
  pthread_cond_t barrier_cond;
  int nthread;      // Number of threads that have reached this round of the barrier
  int round;     // Barrier round
} bstate;

static void
barrier_init(void)
{
  assert(pthread_mutex_init(&bstate.barrier_mutex, NULL) == 0);
  assert(pthread_cond_init(&bstate.barrier_cond, NULL) == 0);
  bstate.nthread = 0;
}

static void 
barrier()
{
  // YOUR CODE HERE
  //
  // Block until all threads have called barrier() and
  // then increment bstate.round.
  //
  //
  // The idea: serialize this function, via the mutex.
  // The first n-1 threads sleep on cond.
  // The last thread resets the barrier then wakes them all.

  // printf("Acquiring mutex\n");
  pthread_mutex_lock(&bstate.barrier_mutex);  // acquire the mutex
  // printf("nthread: %d\n", bstate.nthread);
  // printf("round: %d\n", bstate.round);
  if(++bstate.nthread == nthread){
    // printf("starting last thread branch\n");
    // Last thread to hit the barrier.
    bstate.round++;
    bstate.nthread = 0;
    // Release the lock, so this thread (if n=1) can acquire it on the next round, or (if n>1) waking threads can acquire it.
    // Has to come before next? A thread won't wake until it can get the lock?
    pthread_mutex_unlock(&bstate.barrier_mutex);
    pthread_cond_broadcast(&bstate.barrier_cond);  // wake up every thread sleeping on cond
    // printf("exiting last thread branch\n");
  } else {
    // printf("starting wait branch\n");
    pthread_cond_wait(&bstate.barrier_cond, &bstate.barrier_mutex);  // go to sleep on cond, releasing mutex, acquiring on wake up
    pthread_mutex_unlock(&bstate.barrier_mutex);
    // printf("exiting wait branch\n");
  }
  
}

static void *
thread(void *xa)
{
  long n = (long) xa;
  long delay;
  int i;

  for (i = 0; i < 20000; i++) {
    int t = bstate.round;
    assert (i == t);
    barrier();
    usleep(random() % 100);
  }

  return 0;
}

int
main(int argc, char *argv[])
{
  pthread_t *tha;
  void *value;
  long i;
  double t1, t0;

  if (argc < 2) {
    fprintf(stderr, "%s: %s nthread\n", argv[0], argv[0]);
    exit(-1);
  }
  nthread = atoi(argv[1]);
  tha = malloc(sizeof(pthread_t) * nthread);
  srandom(0);

  barrier_init();

  for(i = 0; i < nthread; i++) {
    assert(pthread_create(&tha[i], NULL, thread, (void *) i) == 0);
  }
  for(i = 0; i < nthread; i++) {
    assert(pthread_join(tha[i], &value) == 0);
  }
  printf("OK; passed\n");
}
