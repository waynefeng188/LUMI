#ifndef _RBUFFER_H_43928jqoetjq_
#define _RBUFFER_H_43928jqoetjq_
#include <stdint.h>

typedef struct _rbuffer{
   char *mem;
   uint64_t size;
   uint64_t avail_data;
   uint64_t free_space;
   uint64_t read;
   uint64_t write;
} rbuffer;


/* ------------------------------------------------------------------------
** Function Declarations
** ------------------------------------------------------------------------ */
#ifdef __cplusplus
extern "C" {
#endif
extern rbuffer *rbuffer_new( uint64_t size );
extern void rbuffer_release( rbuffer *rb );
extern void* rbuffer_set_mem( rbuffer *rb, void *mem, uint64_t size);
extern void rbuffer_reset( rbuffer *rb );
extern uint64_t rbuffer_spacesize( rbuffer *rb );
extern int rbuffer_writeable( rbuffer *rb, uint64_t len );
extern unsigned char *rbuffer_get_wptr( rbuffer *rb, uint64_t *continous_space );
extern void rbuffer_writedone( rbuffer *rb,uint64_t len );
extern uint64_t rbuffer_write( rbuffer *rb,const void *from,uint64_t len );
extern uint64_t rbuffer_datasize( rbuffer *rb );
extern int rbuffer_readable( rbuffer *rb, uint64_t len );
extern const unsigned char *rbuffer_get_rptr( rbuffer *rb,uint64_t *continous_data );
extern void rbuffer_readdone( rbuffer *rb,uint64_t len );
extern uint64_t rbuffer_read( rbuffer *rb,void *to,uint64_t len );
extern rbuffer* rbuffer_clone( rbuffer *rb );
extern rbuffer* rbuffer_sub( rbuffer *rb, uint64_t start, uint64_t len);
extern uint64_t rbuffer_append( rbuffer *rb, rbuffer *from);
#ifdef __cplusplus
}
#endif

#endif /* !_RBUFFER_H_43928jqoetjq_ */
