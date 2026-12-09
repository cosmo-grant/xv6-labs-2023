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
  // TODO: when/why is using prime-many buckets helpful?
  struct spinlock locks[NUM_BUCKETS];
} bcache;

void
binit(void)
{
  initlock(&bcache.lock, "bcache");
  for(int i=0;i<NUM_BUCKETS;i++){
    initlock(&bcache.locks[i], "bcache.bucket");
  }

  for(int i=0; i<NBUF; i++){
    initsleeplock(&bcache.buf[i].lock, "buffer");
  }

}

// Look through buffer cache for block on device dev.
// If not found, allocate a buffer.
// In either case, return locked buffer.
// Key invariant: at most one cached buffer per disk sector.
static struct buf*
bget(uint dev, uint blockno)
{
  struct buf *b;

  acquire(&bcache.locks[blockno % 13]);

  // Is the block already cached?
  for(int i=0; i<NBUF; i++){
    b = &bcache.buf[i];
    if(b->dev == dev && b->blockno == blockno){
      b->refcnt++;
      release(&bcache.locks[blockno % 13]);
      acquiresleep(&b->lock);  // protects reads/writes of block's buffered content
      return b;
    }
  }

  acquire(&bcache.lock);
  for(int i=0; i<NBUF; i++){
    b = &bcache.buf[i];
    // TODO: need to acquire another lock somewhere around here b->blockno
    if(b->refcnt == 0) {
      b->dev = dev;
      b->blockno = blockno;
      b->valid = 0;
      b->refcnt = 1;
      release(&bcache.lock);
      release(&bcache.locks[blockno % 13]);
      acquiresleep(&b->lock);  // protects reads/writes of block's buffered content
      return b;
    }
  }
  release(&bcache.lock);
  release(&bcache.locks[blockno % 13]);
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
void
brelse(struct buf *b)
{
  if(!holdingsleep(&b->lock))
    panic("brelse");

  releasesleep(&b->lock);

  acquire(&bcache.locks[b->blockno % NUM_BUCKETS]);
  b->refcnt--;
  release(&bcache.locks[b->blockno % NUM_BUCKETS]);
}

void
bpin(struct buf *b) {
  acquire(&bcache.locks[b->blockno % NUM_BUCKETS]);
  b->refcnt++;
  release(&bcache.locks[b->blockno % NUM_BUCKETS]);
}

void
bunpin(struct buf *b) {
  acquire(&bcache.locks[b->blockno % NUM_BUCKETS]);
  b->refcnt--;
  release(&bcache.locks[b->blockno % NUM_BUCKETS]);
}


