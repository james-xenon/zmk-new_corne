/* SPDX-License-Identifier: MIT. High-water marks on demand, no sampling task. */
#include <zephyr/kernel.h>
#include "corne_v21.h"
static void thread_usage(const struct k_thread *t,int32_t *v){
    v[0]=v[1]=-1;
#if IS_ENABLED(CONFIG_THREAD_STACK_INFO) && IS_ENABLED(CONFIG_INIT_STACKS)
    size_t unused;int rc=k_thread_stack_space_get(t,&unused);
    if(!rc){v[0]=(int32_t)t->stack_info.size;v[1]=(int32_t)unused;}
#endif
}
int corne_stack_get(int32_t *v){
    thread_usage(k_current_get(),v);thread_usage(&k_sys_work_q.thread,v+2);return 0;
}
