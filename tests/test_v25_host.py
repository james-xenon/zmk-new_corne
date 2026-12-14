"""Host regression for the cache stamp. Exercise production function body."""
import pathlib, tempfile, subprocess
root=pathlib.Path(__file__).resolve().parents[1]
source=(root/'dya/v21/v22/resources.c').read_text()
body=source[source.index('int corne_config_stamp(int32_t *v){'):].split('\n#endif',1)[0]
harness=r"""
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <errno.h>
#define K_NO_WAIT 0
#define MIN(a,b) ((a)<(b)?(a):(b))
#define FIXED_PARTITION_ID(x) 1
struct k_mutex { int locked; };
struct k_mutex settings_lock;
static int k_mutex_lock(struct k_mutex *m,int w){(void)w;if(m->locked)return -EBUSY;m->locked=1;return 0;}
static void k_mutex_unlock(struct k_mutex *m){m->locked=0;}
struct flash_area { uint32_t fa_size; };
static const struct flash_area area={513};
static uint8_t memory[513];
static int read_error, open_error, closed;
static int flash_area_open(int id,const struct flash_area **fa){(void)id;if(open_error)return -EIO;*fa=&area;return 0;}
static int flash_area_read(const struct flash_area *fa,uint32_t off,void *b,size_t n){assert(settings_lock.locked);assert(off+n<=fa->fa_size);if(read_error)return -EIO;memcpy(b,memory+off,n);return 0;}
static void flash_area_close(const struct flash_area *fa){(void)fa;closed++;}
static uint32_t crc32_ieee_update(uint32_t prev,const uint8_t *p,size_t n){uint32_t c=~prev;while(n--){c^=*p++;for(int i=0;i<8;i++)c=(c>>1)^((c&1)?0xedb88320u:0);}return ~c;}
"""
main=r"""
int main(void){
 int32_t a[4],b[4];memset(memory,255,sizeof memory);
 assert(!corne_config_stamp(a));assert(a[2]==513&&a[3]==1&&closed==1);
 assert(!corne_config_stamp(b));assert(!memcmp(a,b,sizeof a));
 memory[512]=42;assert(!corne_config_stamp(b));assert(a[0]!=b[0]&&a[1]!=b[1]);
 settings_lock.locked=1;assert(corne_config_stamp(b)==-EBUSY&&settings_lock.locked);
 settings_lock.locked=0;read_error=1;assert(corne_config_stamp(b)==-EIO&&!settings_lock.locked&&closed==4);
 read_error=0;open_error=1;assert(corne_config_stamp(b)==-EIO&&!settings_lock.locked&&closed==4);
 return 0;
}
"""
with tempfile.TemporaryDirectory() as d:
 p=pathlib.Path(d); (p/'test.c').write_text(harness+body+main)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror',str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
print('Cache stamp: unchanged/changed NVS, lock contention and flash failures passed')
