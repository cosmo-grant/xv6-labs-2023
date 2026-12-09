// Buffer cache.
//
// The buffer cache is a linked list of buf structures holding
// cached copies of disk block contents.  Caching disk blocks
// in memory reduces the number of disk reads and also provides
// a synchronization point for disk blocks used by multiple processes.
//
// Interface:
// * To get a buffer for a particular disk block, call bread.
// * After changing buffer data, call bwrite to write it to disk.
// * When done with the buffer, call brelse.
// * Do not use the buffer after calling brelse.
// * Only one process at a time can use a buffer,
//     so do not keep them longer than necessary.


#include "types.h"
#include "param.h"
#include "spinlock.h"
#include "sleeplock.h"
#include "riscv.h"
#include "defs.h"
#include "fs.h"
#include "buf.h"

#define NUM_BUCKETS 13

struct {
  struct spinlock lock;
  struct buf buf[NBUF];

  // Linked list of all buffers, through prev/next.
  // Sorted by how recently the buffer was used.
  // head.next is most recent, head.prev is least.
  // struct buf head;
  // Why both array of bufs and linked list?
  // Array for storage. Linked list for order.

  // Hash table: hash block numbers, have bcache.bucket lock per hash bucket
  // Use 13 buckets.
  // Hash function? block -> [0, 12], e.g. blockno % 13
  // TODO: when/why is using prime-many buckets helpful?
  struct spinlock locks[NUM_BUCKETS]; // we will index into using % 13 of blockno
} bcache;

void
binit(void)
{
  initlock(&bcache.lock, "bcache");
  for(int i=0;i<NUM_BUCKETS;i++){
    initlock(&bcache.locks[i], "bcache.bucket");
  }

  // Create linked list of buffers
  // bcache.head.prev = &bcache.head;
  // bcache.head.next = &bcache.head;
  // for(b = bcache.buf; b < bcache.buf+NBUF; b++){
  //   b->next = bcache.head.next;
  //   b->prev = &bcache.head;
  //   initsleeplock(&b->lock, "buffer");
  //   bcache.head.next->prev = b;
  //   bcache.head.next = b;
  for(int i=0; i<NBUF; i++){
    initsleeplock(&bcache.buf[i].lock, "buffer");
  }

  // Idea:
  //   bcache.head is a dummy node, not holding disk data, just pointers
  //   at end of iteration, bcache.head's next is first node of list
  //     and first node of list's previous is bcache.head
}

// Look through buffer cache for block on device dev.
// If not found, allocate a buffer.
// In either case, return locked buffer.
// Key invariant: at most one cached buffer per disk sector.
static struct buf*
bget(uint dev, uint blockno)
{
  struct buf *b;

  // acquire(&bcache.locks[blockno % 13]);
  // acquire(&bcache.lock);  // protects info about which blocks are cached

  // Is the block already cached?
  for(int i=0; i<NBUF; i++){
    b = &bcache.buf[i];
    acquire(&bcache.locks[i % 13]);
    if(b->dev == dev && b->blockno == blockno){
      b->refcnt++;
      release(&bcache.locks[i % 13]);
      // release(&bcache.locks[blockno % 13]);
      acquiresleep(&b->lock);  // protects reads/writes of block's buffered content
      return b;
    }
    release(&bcache.locks[i % 13]);
  }

  // Not cached.
  // Recycle the least recently used (LRU) unused buffer.
  // for(b = bcache.head.prev; b != &bcache.head; b = b->prev){
  //   if(b->refcnt == 0) {
  //     b->dev = dev;
  //     b->blockno = blockno;
  //     b->valid = 0;
  //     b->refcnt = 1;
  //     release(&bcache.locks[blockno % 13]);
  //     acquiresleep(&b->lock);  // protects reads/writes of block's buffered content
  //     return b;
  //   }

  acquire(&bcache.lock);
  for(int i=0; i<NBUF; i++){
    b = &bcache.buf[i];
    acquire(&bcache.locks[i % 13]);
    if(b->refcnt == 0) {
      b->dev = dev;
      b->blockno = blockno;
      b->valid = 0;
      b->refcnt = 1;
      release(&bcache.locks[i % 13]);
      release(&bcache.lock);
      // release(&bcache.locks[blockno % 13]);
      acquiresleep(&b->lock);  // protects reads/writes of block's buffered content
      return b;
    }
    release(&bcache.locks[i % 13]);
  }
  release(&bcache.lock);
  panic("bget: no buffers");
}

// Return a locked buf with the contents of the indicated block.
struct buf*
bread(uint dev, uint blockno)
{
  struct buf *b;

  b = bget(dev, blockno);
  if(!b->valid) {
    virtio_disk_rw(b, 0);
    b->valid = 1;
  }
  return b;
}

// Write b's contents to disk.  Must be locked.
void
bwrite(struct buf *b)
{
  if(!holdingsleep(&b->lock))
    panic("bwrite");
  virtio_disk_rw(b, 1);
}

// Release a locked buffer.
// Move to the head of the most-recently-used list.
void
brelse(struct buf *b)
{
  if(!holdingsleep(&b->lock))
    panic("brelse");

  releasesleep(&b->lock);

  int offset = (b - bcache.buf);
  acquire(&bcache.locks[offset % 13]);
  b->refcnt--;
  // if (b->refcnt == 0) {
    // no one is waiting for it.
    // b->next->prev = b->prev;
    // b->prev->next = b->next;
    // b->next = bcache.head.next;
    // b->prev = &bcache.head;
    // bcache.head.next->prev = b;
    // bcache.head.next = b;
  // }
  
  release(&bcache.locks[offset % 13]);
  // release(&bcache.lock);
}

void
bpin(struct buf *b) {
  int offset = (b - bcache.buf);
  // acquire(&bcache.lock);
  acquire(&bcache.locks[offset % 13]);
  b->refcnt++;
  release(&bcache.locks[offset % 13]);
  // release(&bcache.lock);
}

void
bunpin(struct buf *b) {
  int offset = (b - bcache.buf);
  // acquire(&bcache.lock);
  acquire(&bcache.locks[offset % 13]);
  b->refcnt--;
  release(&bcache.locks[offset % 13]);
  // release(&bcache.lock);
}


