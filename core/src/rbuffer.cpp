#include <stdlib.h>
#include <string.h>
#include "rbuffer.h"
#include <mutex>

std::mutex bufferMtx;

rbuffer* rbuffer_new( uint64_t size )
{
   rbuffer *inst;
   inst = (rbuffer *)malloc(sizeof(rbuffer));
   if(NULL == inst)
      return NULL;

   memset((void *)inst, 0, sizeof(rbuffer));
   
   if (size > 0)
      inst->mem = (char*)malloc(size);
   else
      inst->mem = NULL;

   if (NULL != inst->mem) {
      inst->size = size;
      inst->free_space = inst->size;
   }

   return inst;
}

void rbuffer_release( rbuffer *rb )
{
   std::lock_guard<std::mutex> lock(bufferMtx);
   if(nullptr == rb)
      return;
   
   if (nullptr != rb->mem)
   {
      free((void *)rb->mem);
   }
   free((void *)rb);
   
   return;
}

void* rbuffer_set_mem( rbuffer *rb, void *mem, uint64_t size)
{
   void *oldMem = NULL;

   if(NULL == rb || NULL == mem)
      return NULL;

   oldMem = rb->mem;
   rb->mem = NULL;
   rb->size = 0;
   if (NULL != mem && size > 0) {
      rb->mem = (char*)mem;
      rb->size = size;
   }
   rbuffer_reset(rb);

   return oldMem;
}

void rbuffer_reset( rbuffer *rb )
{
   if(NULL == rb)
      return;

   rb->avail_data = 0;
   rb->free_space = rb->size;
   rb->read = 0;
   rb->write = 0;
   
   return;
}


uint64_t rbuffer_spacesize( rbuffer *rb )
{
   if(NULL == rb)
      return 0;
   
   return rb->free_space;
}


int rbuffer_writeable( rbuffer *rb, uint64_t len )
{
   if(NULL == rb)
      return 0;
   
   if( rb->free_space >= len )
      return 1;
   
   return 0;
}


unsigned char *rbuffer_get_wptr( rbuffer *rb, uint64_t *continous_space )
{
   uint64_t continous_space_cnt;
   unsigned char *wptr = 0;

   if(NULL == rb || NULL == rb->mem)
      return NULL;
   
   if( rb->read > rb->write )
      continous_space_cnt = rb->read - rb->write;
   else if( rb->read == rb->write ) {
      if (rb->free_space > 0)
         continous_space_cnt = rb->size - rb->write;
      else
         continous_space_cnt  = 0;
   }
   else
      continous_space_cnt = rb->size - rb->write;
   
   if( 0 != continous_space_cnt)
      wptr = (unsigned char*)&rb->mem[rb->write];
   if(NULL != continous_space)
      *continous_space = continous_space_cnt;

   return wptr;
}


void rbuffer_writedone( rbuffer *rb, uint64_t len )
{
   if(NULL == rb)
      return;
   
   rb->write += len;
   rb->avail_data += len;
   rb->free_space -= len;
   if( rb->write >= rb->size )
      rb->write = 0;

   return;
}


uint64_t rbuffer_write( rbuffer *rb, const void *from, uint64_t len )
{
   if(NULL == rb || NULL == from || 0 == len)
      return 0;
   
   if (NULL == rb->mem)
      return 0;

   if(len > rb->free_space)
      len = rb->free_space;

   if (rb->write + len <= rb->size) {
      memcpy((void*)&rb->mem[rb->write], from, len );
      rb->write += len;

      if( rb->write == rb->size )
         rb->write = 0;
   }
   else {
      char *part1 =  (char *)from;
      uint64_t part1_len = rb->size - rb->write;
      char *part2 = part1 + part1_len;
      uint64_t part2_len = len - part1_len;
	   
      memcpy((void*)&rb->mem[rb->write], (void *)part1, part1_len);
	   
      rb->write = 0;
      memcpy((void*)&rb->mem[rb->write], (void *)part2, part2_len);
      rb->write = part2_len;
   }
   
   rb->avail_data += len;
   rb->free_space -= len;

   return len;
}


uint64_t rbuffer_datasize( rbuffer *rb )
{
   if(NULL == rb)
      return 0;
  
   return rb->avail_data;
}


int rbuffer_readable( rbuffer *rb, uint64_t len )
{
   if(NULL == rb)
      return 0;

   if( rb->avail_data >= len )
      return 1;
   
   return 0;
}


const unsigned char *rbuffer_get_rptr( rbuffer *rb, uint64_t *continous_data )
{
   uint64_t continous_data_cnt;
   unsigned char *rptr = NULL;

   if(NULL == rb || NULL == rb->mem)
      return NULL;
   
   if( rb->write > rb->read )
      continous_data_cnt = rb->write - rb->read;
   else if (rb->write == rb->read)
   {
      if (rb->avail_data > 0)
         continous_data_cnt = rb->size - rb->read;
      else
         continous_data_cnt = 0;
   }
   else
      continous_data_cnt = rb->size - rb->read;
   if(0 != continous_data_cnt)
      rptr = (unsigned char*)&rb->mem[rb->read];
   if(0 != continous_data)
      *continous_data = continous_data_cnt;

   return rptr;
}


void rbuffer_readdone( rbuffer *rb, uint64_t len )
{
   if(NULL == rb)
      return;

   rb->read += len;
   rb->free_space += len;
   rb->avail_data -= len;
   if( rb->read >= rb->size )
      rb->read = 0;
   
   if(0 == rb->avail_data) {
      rb->read = 0;
      rb->write = 0;
   }

   return;
}


uint64_t rbuffer_read( rbuffer *rb, void *to, uint64_t len )
{
   if(NULL == rb || NULL == to || 0 == len)
      return 0;

   if (NULL == rb->mem)
      return 0;

   if(len > rb->avail_data)
      len = rb->avail_data;

   if (rb->read + len <= rb->size) {
      memcpy(to,(void*)&rb->mem[rb->read], len);
      rb->read += len;
	  
      if( rb->read == rb->size )
         rb->read = 0;
   }
   else {
      char *part1 =  (char *)to;
      uint64_t part1_len = rb->size - rb->read;
      char *part2 = part1 + part1_len;
      uint64_t part2_len = len - part1_len;

      memcpy((void *)part1,(void*)&rb->mem[rb->read], part1_len);
      rb->read = 0;
      memcpy((void *)part2,(void*)&rb->mem[rb->read], part2_len);
      rb->read = part2_len;
   }

   rb->free_space += len;
   rb->avail_data -= len;
   if(0 == rb->avail_data) {
      rb->read = 0;
      rb->write = 0;
   }

   return len;
}

rbuffer* rbuffer_clone( rbuffer *base )
{
   rbuffer *src = (rbuffer *)base;
   rbuffer *copy = NULL;
   uint64_t datalen;

   if(NULL == src || (datalen = rbuffer_datasize(src)) == 0)
      return NULL;

   if (NULL == src->mem)
      return NULL;

   copy = rbuffer_new(src->size);
   if (NULL != copy && NULL != copy->mem) {
      memcpy((void *)copy->mem, (const void *)src->mem, src->size);
      copy->avail_data = src->avail_data;
     copy->free_space = src->free_space;
     copy->read = src->read;
     copy->write = src->write;
   }

   return copy;
}


rbuffer* rbuffer_sub( rbuffer *rb, uint64_t start, uint64_t len)
{
   rbuffer *sub;
   uint64_t sublen;
   uint64_t readptr;

   if (NULL == rb)
      return NULL;

   if (start >= rb->size || 0 == len || NULL == rb->mem)
      return NULL;

   sublen = rb->avail_data - start;
   if (sublen > len)
      sublen = len;

   sub = rbuffer_new(sublen);
   if (NULL == sub)
      return NULL;

   readptr = rb->read + start;
   if (readptr + sublen <= rb->size)
      rbuffer_write(sub, (const void *)&rb->mem[readptr], sublen);
   else {
      uint64_t part1_len = rb->size - readptr;
      uint64_t part2_len = sublen - part1_len;

      rbuffer_write(sub, (const void *)&rb->mem[readptr], part1_len);
      rbuffer_write(sub, (const void *)&rb->mem[0], part2_len);
   }
   
   return sub;
}

uint64_t rbuffer_append( rbuffer *rb, rbuffer *from)
{
   uint64_t copyLen = 0, part1_len, part2_len;

   if (NULL == rb || NULL == from)
      return 0;

   if (NULL == rb->mem || NULL == from->mem)
      return 0;

   copyLen = from->avail_data;
   if (copyLen > rb->free_space)
      copyLen = rb->free_space;
   part1_len = from->size - from->read;
   if (part1_len >= copyLen) {
      part1_len = copyLen;
      part2_len = 0;
   }
   else
      part2_len = copyLen - part1_len;


   if (part1_len > 0)
      rbuffer_write(rb, (const void *)&from->mem[from->read], part1_len);
   if (part2_len > 0)
      rbuffer_write(rb, (const void *)&from->mem[0], part2_len);

   return copyLen;
}
