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
  struct spinlock reclaimlock;
  struct buf buf[NBUF];
  // TODO: when/why is using prime-many buckets helpful?
  struct spinlock bufferlocks[NBUF];
} bcache;

void
binit(void)
{
  initlock(&bcache.reclaimlock, "bcache");
  for(int i=0;i<NBUF;i++){
    initlock(&bcache.bufferlocks[i], "bcache.bucket");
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

  // Is the block already cached?
  // RACE: buffer b has refcount 0 for blockno 1
  for(int i=0; i<NBUF; i++){
    b = &bcache.buf[i];
    if(b->dev == dev && b->blockno == blockno){
      // RACE: P2 is here, has blocklock1, preparing to claim b for block1
      acquire(&bcache.bufferlocks[i]);
      if(b->dev == dev && b->blockno == blockno){
        b->refcnt++;
        release(&bcache.bufferlocks[i]);
        acquiresleep(&b->lock);  // protects reads/writes of block's buffered content
        return b;
      }
      release(&bcache.bufferlocks[i]);
    }
  }

  // Maybe a rival process has messed with the cache meanwhile!

  acquire(&bcache.reclaimlock);

  // Rescanning in case the cache has changed meanwhile, but this time with a global lock!
  for(int i=0; i<NBUF; i++){
    b = &bcache.buf[i];
    if(b->dev == dev && b->blockno == blockno){
      // RACE: P2 is here, has blocklock1, preparing to claim b for block1
      acquire(&bcache.bufferlocks[i]);
      b->refcnt++;
      release(&bcache.bufferlocks[i]);
      release(&bcache.reclaimlock);
      acquiresleep(&b->lock);  // protects reads/writes of block's buffered content
      return b;
    }
  }

  for(int i=0; i<NBUF; i++){  // TODO: could do a few extra rounds in case of pathological scheduling
    b = &bcache.buf[i];
    acquire(&bcache.bufferlocks[i]);
    if (b->refcnt == 0) {
      // RACE: P1 is here, has reclaimlock and blocklock0, preparing to grab this buffer for block0
      b->dev = dev;
      b->blockno = blockno;
      b->valid = 0;
      b->refcnt = 1;
      release(&bcache.bufferlocks[i]);
      release(&bcache.reclaimlock);
      acquiresleep(&b->lock);  // protects reads/writes of block's buffered content
      return b;
    }
    release(&bcache.bufferlocks[i]);
  }
  release(&bcache.reclaimlock);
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

  acquire(&bcache.bufferlocks[b - bcache.buf]);
  b->refcnt--;
  release(&bcache.bufferlocks[b - bcache.buf]);
}

void
bpin(struct buf *b) {
  acquire(&bcache.reclaimlock);
  acquire(&bcache.bufferlocks[b - bcache.buf]);
  b->refcnt++;
  release(&bcache.bufferlocks[b - bcache.buf]);
  release(&bcache.reclaimlock);
}

void
bunpin(struct buf *b) {
  acquire(&bcache.reclaimlock);
  acquire(&bcache.bufferlocks[b - bcache.buf]);
  b->refcnt--;
  release(&bcache.bufferlocks[b - bcache.buf]);
  release(&bcache.reclaimlock);
}


