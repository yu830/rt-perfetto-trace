#ifndef RT_CONFIG_H__
#define RT_CONFIG_H__

#define RT_NAME_MAX                 8
#define RT_ALIGN_SIZE               4
#define RT_THREAD_PRIORITY_MAX      32
#define RT_TICK_PER_SECOND          1000
#define RT_USING_OVERFLOW_CHECK
#define RT_USING_HOOK
#define RT_HOOK_USING_FUNC_PTR
#define RT_IDLE_HOOK_LIST_SIZE      4
#define IDLE_THREAD_STACK_SIZE      256

#define RT_USING_SEMAPHORE
#define RT_USING_MUTEX
#define RT_USING_NOHEAP

#endif /* RT_CONFIG_H__ */
