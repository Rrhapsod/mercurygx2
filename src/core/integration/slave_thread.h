// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
/* One worker thread (slave_thread.c). start: 1 when it runs loop() on `core`.
 * sleep blocks until a signal (signals are counted). */
int mgx_slave_thread_start(unsigned core, void (*loop)(void));
void mgx_slave_thread_join(void);
void mgx_slave_thread_sleep(void);
void mgx_slave_thread_signal(void);
void mgx_slave_thread_relax(void);
#ifdef __cplusplus
}
#endif
