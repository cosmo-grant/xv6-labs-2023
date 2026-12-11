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
  struct spinlock blocklocks[NUM_BUCKETS];
} bcache;

void
binit(void)
{
  initlock(&bcache.reclaimlock, "bcache");
  for(int i=0;i<NUM_BUCKETS;i++){
    initlock(&bcache.blocklocks[i], "bcache.bucket");
  }

  for(int i=0; i<NBUF; i++){
    initsleeplock(&bcache.buf[i].lock, "buffer");
  }

}

static struct buf*
bget(uint dev, uint blockno)
{
  if(dev != 1){
    panic("bget");
  }
  acquiresleep(&bcache.buf[blockno].lock);
  bcache.buf[blockno].blockno = blockno;
  bcache.buf[blockno].dev = dev;
  bcache.buf[blockno].refcnt++;
  return &bcache.buf[blockno];
}

void
brelse(struct buf *b)
{
  b->refcnt--;
  releasesleep(&b->lock);
}
// Look through buffer cache for block on device dev.
// If not found, allocate a buffer.
// In either case, return locked buffer.
// Key invariant: at most one cached buffer per disk sector.
// static struct buf*
// bget_(uint dev, uint blockno)
// {
//   struct buf *b;
//   int old_blockno;
//
//   for(int i=0; i<NBUF; i++){
//     for(int j=0; j<NBUF; j++){
//       if (i != j && bcache.buf[i].blockno == bcache.buf[j].blockno && bcache.buf[i].blockno != 0){
//         printf("Buffers %d %d have same block number %d\n", i, j, bcache.buf[i].blockno);
//         panic("bget");
//       }
//     }
//   }
//
//   acquire(&bcache.blocklocks[blockno % 13]);
//
//   // Is the block already cached?
//   // RACE: buffer b has refcount 0 for blockno 1
//   for(int i=0; i<NBUF; i++){
//     b = &bcache.buf[i];
//     if(b->dev == dev && b->blockno == blockno){
//       // RACE: P2 is here, has blocklock1, preparing to claim b for block1
//       b->refcnt++;
//       release(&bcache.blocklocks[blockno % 13]);
//       acquiresleep(&b->lock);  // protects reads/writes of block's buffered content
//       return b;
//     }
//   }
//
//   release(&bcache.blocklocks[blockno % 13]);
//
//   // Maybe a rival process has messed with the cache meanwhile!
//
//   acquire(&bcache.reclaimlock);
//   acquire(&bcache.blocklocks[blockno % 13]);
//
//   // Rescanning in case the cache has changed meanwhile, but this time with a global lock!
//   for(int i=0; i<NBUF; i++){
//     b = &bcache.buf[i];
//     if(b->dev == dev && b->blockno == blockno){
//       // RACE: P2 is here, has blocklock1, preparing to claim b for block1
//       b->refcnt++;
//       release(&bcache.blocklocks[blockno % 13]);
//       release(&bcache.reclaimlock);
//       acquiresleep(&b->lock);  // protects reads/writes of block's buffered content
//       return b;
//     }
//   }
//
//   for(int i=0; i<NBUF; i++){  // TODO: could do a few extra rounds in case of pathological scheduling
//     b = &bcache.buf[i];
//     old_blockno = b->blockno;
//     if ((old_blockno % 13) != (blockno % 13)) {
//       acquire(&bcache.blocklocks[old_blockno % 13]);
//     }
//     if (b->blockno == old_blockno && b->refcnt == 0) {
//       // RACE: P1 is here, has reclaimlock and blocklock0, preparing to grab this buffer for block0
//       b->dev = dev;
//       b->blockno = blockno;
//       b->valid = 0;
//       b->refcnt = 1;
//       if ((old_blockno % 13) != (blockno % 13)) {
//         release(&bcache.blocklocks[old_blockno % 13]);
//       }
//       release(&bcache.blocklocks[blockno % 13]);
//       release(&bcache.reclaimlock);
//       acquiresleep(&b->lock);  // protects reads/writes of block's buffered content
//       return b;
//     }
//     if ((old_blockno % 13) != (blockno % 13)) {
//       release(&bcache.blocklocks[old_blockno % 13]);
//     }
//   }
//   release(&bcache.blocklocks[blockno % 13]);
//   release(&bcache.reclaimlock);
//   panic("bget: no buffers");
// }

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
// void
// brelse_(struct buf *b)
// {
//   if(!holdingsleep(&b->lock))
//     panic("brelse");
//
//   releasesleep(&b->lock);
//
//   acquire(&bcache.blocklocks[b->blockno % NUM_BUCKETS]);
//   b->refcnt--;
//   release(&bcache.blocklocks[b->blockno % NUM_BUCKETS]);
// }

void
bpin(struct buf *b) {
  acquire(&bcache.reclaimlock);
  acquire(&bcache.blocklocks[b->blockno % NUM_BUCKETS]);
  b->refcnt++;
  release(&bcache.blocklocks[b->blockno % NUM_BUCKETS]);
  release(&bcache.reclaimlock);
}

void
bunpin(struct buf *b) {
  acquire(&bcache.reclaimlock);
  acquire(&bcache.blocklocks[b->blockno % NUM_BUCKETS]);
  b->refcnt--;
  release(&bcache.blocklocks[b->blockno % NUM_BUCKETS]);
  release(&bcache.reclaimlock);
}


