// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (c) 2019 MediaTek Inc.
 */
#include <linux/seq_file.h>
#include <linux/proc_fs.h>
#include <linux/cpumask.h>
#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/kobject.h>
#include <linux/device.h>
#include <linux/slab.h>
#include <linux/miscdevice.h>
#include <linux/proc_fs.h>
#include <linux/preempt.h>
#include <linux/trace_events.h>
#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/cpufreq.h>
#include <linux/pm_qos.h>
#include <linux/sort.h>
#include <linux/mutex.h>

#ifndef CREATE_TRACE_POINTS
#define CREATE_TRACE_POINTS
#endif
#include "powerhal_trace_event.h"
#include "powerhal_cpu_ctrl.h"
#include "fpsgo_frame_info.h"
//#include "mtk_perfmgr_internal.h"
/* PROCFS */
#ifdef PROC_FOPS_RW
#undef PROC_FOPS_RW
#endif
#define PROC_FOPS_RW(name) \
static const struct proc_ops perfmgr_ ## name ## _proc_fops = { \
	.proc_read	= perfmgr_ ## name ## _proc_show, \
	.proc_write	= perfmgr_ ## name ## _proc_write,\
	.proc_open	= perfmgr_proc_open, \
}

#ifdef PROC_FOPS_RO
#undef PROC_FOPS_RO
#endif
#define PROC_FOPS_RO(name) \
static const struct proc_ops perfmgr_ ## name ## _proc_fops = { \
	.proc_read	= perfmgr_ ## name ## _proc_show, \
	.proc_open	= perfmgr_proc_open, \
}


#ifdef PROC_ENTRY
#undef PROC_ENTRY
#endif

#define PROC_ENTRY(name) {__stringify(name), &perfmgr_ ## name ## _proc_fops}


#define show_debug(fmt, x...) \
	do { \
		if (debug_enable) \
			pr_debug(fmt, ##x); \
	} while (0)

#define CORE_MAX 8

typedef struct _cpufreq {
	int min;
	int max;
} _cpufreq;

static unsigned int policy_max[CORE_MAX];
static struct _cpufreq core_freq_to_set[CORE_MAX];
static struct freq_qos_request freq_min_request[CORE_MAX];
static struct freq_qos_request freq_max_request[CORE_MAX];
static int cpu_mapping_policy[CORE_MAX];

// ADPF
#define ADPF_MAX_SESSION 64
#define ADPF_MAX_CALLBACK 64
static int enable_cpu_timing_hint = 1;
static struct _SESSION *sessionList[ADPF_MAX_SESSION];
static adpfCallback adpfCallbackList[ADPF_MAX_CALLBACK];
static DEFINE_MUTEX(adpf_mutex);
static struct _SESSION sessions[ADPF_MAX_SESSION];
static struct _SESSION_WORK_DURATION durations[ADPF_MAX_SESSION][ADPF_MAX_THREAD];

static void _adpf_systrace(int tgid, long val, const char *fmt, ...)
{
	char log[256];
	va_list args;
	int len;
	char buf[256];

	memset(log, ' ', sizeof(log));
	va_start(args, fmt);
	len = vsnprintf(log, sizeof(log), fmt, args);
	va_end(args);

	if (unlikely(len < 0))
		return;
	else if (unlikely(len == 256))
		log[255] = '\0';

	len = snprintf(buf, sizeof(buf), "C|%d|%s|%ld\n", tgid, log, val);
	if (unlikely(len < 0))
		return;
	else if (unlikely(len == 256))
		buf[255] = '\0';

	trace_powerhal_adpf(buf);
}

static void _cpu_ctrl_systrace(int val, const char *fmt, ...)
{
	char log[256];
	va_list args;
	int len;
	char buf[256];

	memset(log, ' ', sizeof(log));
	va_start(args, fmt);
	len = vsnprintf(log, sizeof(log), fmt, args);
	va_end(args);

	if (unlikely(len < 0))
		return;
	else if (unlikely(len == 256))
		log[255] = '\0';

	len = snprintf(buf, sizeof(buf), "C|%d|%s|%d\n", current->pid, log, val);
	if (unlikely(len < 0))
		return;
	else if (unlikely(len == 256))
		buf[255] = '\0';

	trace_powerhal_cpu_freq_user_setting(buf);
}

char *perfmgr_copy_from_user_for_proc(const char __user *buffer, size_t count)
{
	char *buf = (char *)__get_free_page(GFP_USER);

	if (!buf)
		return NULL;

	if (count >= PAGE_SIZE)
		goto out;

	if (copy_from_user(buf, buffer, count))
		goto out;

	buf[count] = '\0';

	return buf;

out:
	free_page((unsigned long)buf);

	return NULL;
}

int update_userlimit_cpufreq_max(int cid, int value)
{
	int ret = -1;

	ret = freq_qos_update_request(&(freq_max_request[cid]), value);
	_cpu_ctrl_systrace(value, "powerhal_cpu_ctrl c%d Max", cid);

	return ret;
}

int update_userlimit_cpufreq_min(int cid, int value)
{
	int ret = -1;

	ret = freq_qos_update_request(&(freq_min_request[cid]), value);
	_cpu_ctrl_systrace(value, "powerhal_cpu_ctrl c%d min", cid);

	return ret;
}

static int perfmgr_proc_open(struct inode *inode, struct file *file)
{
	file->private_data = inode->i_private;

	return 0;
}

static ssize_t perfmgr_perfserv_freq_proc_write(
		struct file *filp, const char *ubuf,
		size_t cnt, loff_t *_data)
{
	int i = 0, j, policy, cpu = 0, data;
	unsigned int arg_num = 3;
	char *tok, *tmp;
	char *buf = perfmgr_copy_from_user_for_proc(ubuf, cnt);
	//int ret = 0;
	int update_failed = 0;

	if (!buf) {
		pr_debug("buf is null\n");
		goto out1;
	}

	tmp = buf;
	while ((tok = strsep(&tmp, " ")) != NULL) {
		if (cpu < 0 || cpu >= CORE_MAX) {
			pr_debug("@%s: cpu number error: %d\n", __func__, i);
			goto out;
		}

		if (i == arg_num) {
			pr_debug("@%s: number of arguments > %d\n", __func__, arg_num);
			goto out;
		}

		if (kstrtoint(tok, 10, &data)) {
			pr_debug("@%s: invalid input: %s\n", __func__, tok);
			goto out;
		} else {
			if (i == 0)
				cpu = data;
			else if (i == 1) { /* min */
				policy = cpu_mapping_policy[cpu];
				for(j=0; j<CORE_MAX; j++) {
					if(cpu_mapping_policy[j] == policy)
						core_freq_to_set[j].min = data;
				}
			} else { /* max */
				policy = cpu_mapping_policy[cpu];
				for(j=0; j<CORE_MAX; j++) {
					if(cpu_mapping_policy[j] == policy)
						core_freq_to_set[j].max =
							(data != 0) ? data : policy_max[policy];
				}
			}
			i++;
		}
	}

	if (i < arg_num) {
		pr_info("@%s: number of arguments %d < %d\n", __func__, i, arg_num);
	} else {
		if ((update_userlimit_cpufreq_max(cpu_mapping_policy[cpu], core_freq_to_set[cpu].max) < 0) ||
		(update_userlimit_cpufreq_min(cpu_mapping_policy[cpu], core_freq_to_set[cpu].min) < 0)) {
			pr_info("update cpufreq failed.");
			update_failed = 1;
		}
	}

out:
	free_page((unsigned long)buf);
out1:
	if (update_failed)
		return -1;
	else
		return cnt;
}

static ssize_t perfmgr_perfserv_freq_proc_show(struct file *file,
		char __user *ubuf, size_t count, loff_t *ppos)
{
	int i, n = 0;
	char buffer[512] = "";
	char _buf[64] = "";

	if (*ppos != 0)
		goto out;

	for (i = 0; i < CORE_MAX; i++) {
		if(scnprintf(_buf, 64, "%d %d ", core_freq_to_set[i].min,
			core_freq_to_set[i].max) != strlen(_buf))
			return -EINVAL;
		strncat(buffer, _buf, strlen(_buf));
	}
	n = scnprintf(buffer, 512, "%s\n", buffer);

out:
	if (n < 0)
		return -EINVAL;

	return simple_read_from_buffer(ubuf, count, ppos, buffer, n);
}

static ssize_t perfmgr_enable_cpu_timing_hint_proc_write(struct file *filp,
		const char *ubuf, size_t cnt, loff_t *data)
{
	char buf[64];
	int value;
	int ret;

	if (cnt >= sizeof(buf) || copy_from_user(buf, ubuf, cnt))
		return -EINVAL;

	buf[cnt] = 0;
	ret = kstrtoint(buf, 10, &value);
	if (ret < 0)
		return ret;

	enable_cpu_timing_hint = value;

	return cnt;
}

static ssize_t perfmgr_enable_cpu_timing_hint_proc_show(struct file *file,
		char __user *ubuf, size_t count, loff_t *ppos)
{
	int n = 0;
	char buffer[64];

	if (*ppos != 0)
		goto out;
	n = scnprintf(buffer, 64, "%d\n", enable_cpu_timing_hint);
out:
	if (n < 0)
		return -EINVAL;

	return simple_read_from_buffer(ubuf, count, ppos, buffer, n);
}

PROC_FOPS_RW(perfserv_freq);
PROC_FOPS_RW(enable_cpu_timing_hint);

int adpf_register_callback(adpfCallback callback)
{
	int i = 0;

	if (!enable_cpu_timing_hint)
		return 0;

	mutex_lock(&adpf_mutex);
	while (i < ADPF_MAX_CALLBACK) {
		if (adpfCallbackList[i] == NULL) {
			adpfCallbackList[i] = callback;
			break;
		}
		i++;
	}
	mutex_unlock(&adpf_mutex);

	if (i > ADPF_MAX_CALLBACK) {
		pr_debug("%s error: %d", __func__, i);
		return -1;
	}

	return 0;
}
EXPORT_SYMBOL(adpf_register_callback);

int adpf_unregister_callback(int idx)
{
	if (!enable_cpu_timing_hint)
		return 0;

	mutex_lock(&adpf_mutex);
	if (idx < 0 || idx >= ADPF_MAX_CALLBACK) {
		pr_debug("%s error: %d", __func__, idx);
		mutex_unlock(&adpf_mutex);
		return -1;
	}

	adpfCallbackList[idx] = NULL;
	mutex_unlock(&adpf_mutex);

	return idx;
}
EXPORT_SYMBOL(adpf_unregister_callback);

int adpf_notify_callback(unsigned int cmd, unsigned int sid)
{
	int i = 0;
	struct _SESSION session;

	if (!enable_cpu_timing_hint)
		return 0;

	mutex_lock(&adpf_mutex);
	if (sid >= ADPF_MAX_SESSION || sessionList[sid] == NULL) {
		pr_debug("[%s] error",  __func__);
		mutex_unlock(&adpf_mutex);
		return -1;
	}

	memcpy(&session, sessionList[sid], sizeof(struct _SESSION));
	for (i = 0; i < session.work_duration_size; i++) {
		session.workDuration[i]->timeStampNanos =
				sessionList[sid]->workDuration[i]->timeStampNanos;
		session.workDuration[i]->durationNanos =
				sessionList[sid]->workDuration[i]->durationNanos;
	}
	session.cmd = cmd;

	pr_debug("[%s] callback start, cmd: %d, sid: %d, tgid: %d, uid: %d",  __func__,
			session.cmd, session.sid, session.tgid, session.uid);
	for (i = 0; i < ADPF_MAX_CALLBACK; i++) {
		if (adpfCallbackList[i])
			adpfCallbackList[i](&session);
	}
	mutex_unlock(&adpf_mutex);

	return 0;
}

/**
 * This is a temporary workaround to mitigate the abuse of ADPF by systemui.
 * It checks if the given pid belongs to the systemui process.
 * If it does, the request will be ignored.
 */
bool check_pid_for_systemui(int pid)
{
	struct task_struct *tsk = NULL;
	char tmp_thread_name[16];

	rcu_read_lock();
	tsk = find_task_by_vpid(pid);
	if (tsk) {
		get_task_struct(tsk);
		strscpy(tmp_thread_name, tsk->comm, 16);
		tmp_thread_name[15] = '\0';
		put_task_struct(tsk);
	} else
		tmp_thread_name[0] = '\0';
	rcu_read_unlock();

	if (strstr(tmp_thread_name, "ndroid.systemui"))
		return true;
	else
		return false;
}

int adpf_create_session_hint(unsigned int sid, unsigned int tgid,
							unsigned int uid, int *threadIds,
							int threadIds_size, long durationNanos)
{
	char log[256];

	if (!enable_cpu_timing_hint)
		return 0;

	mutex_lock(&adpf_mutex);
	if (sid >= ADPF_MAX_SESSION || sessionList[sid]->used == SESSION_USED) {
		pr_debug("[%s] sid error: %d",  __func__, sid);
		mutex_unlock(&adpf_mutex);
		return -1;
	}

	pr_debug("[%s] sid: %d, tgid: %d, uid: %d, threadIds_size: %d",
			__func__, sid, tgid, uid, threadIds_size);

	sessionList[sid]->sid = sid;
	sessionList[sid]->tgid = tgid;
	sessionList[sid]->uid = uid;
	sessionList[sid]->threadIds_size = threadIds_size;
	sessionList[sid]->durationNanos = durationNanos;
	memcpy(sessionList[sid]->threadIds, threadIds, threadIds_size*sizeof(int));
	sessionList[sid]->used = SESSION_USED;

	mutex_unlock(&adpf_mutex);

	if (check_pid_for_systemui(tgid)) {
		pr_info("[%s] systemui detected, ignore the request", __func__);
		return 0;
	}

	adpf_notify_callback(ADPF_CREATE_HINT_SESSION, sid);

	if (snprintf(log, 256, "%s", "adpf_status") < 0) {
		pr_debug("[%s] snprintf failed!",  __func__);
		return -1;
	}

	_adpf_systrace(tgid, ADPF_CREATE_HINT_SESSION, log);

	if (snprintf(log, 256, "%s", "adpf_target") < 0) {
		pr_debug("[%s] snprintf failed!",  __func__);
		return -1;
	}

	_adpf_systrace(tgid, durationNanos, log);

	return 0;
}

int adpf_get_cpu_headroom(void)
{
	int headroom = -1;
	int perf_idx = fpsgo_max_render_blc();

	if (perf_idx < 0 || perf_idx > 100) {
		pr_debug("[%s] invalid perf_idx: %d", __func__, perf_idx);
		return -1;
	}

	headroom = 100 - perf_idx;

	return headroom;
}

int adpf_get_hint_session_preferred_rate(long long *preferredRate)
{
	// Implement in the native layer

	return 0;
}

int adpf_update_work_duaration(unsigned int sid, long targetDurationNanos)
{
	char log[256];
	int tgid = 0;

	if (!enable_cpu_timing_hint)
		return 0;

	mutex_lock(&adpf_mutex);
	if (sid >= ADPF_MAX_SESSION || sessionList[sid]->used == SESSION_UNUSED) {
		pr_debug("[%s] sid error: %d", __func__, sid);
		mutex_unlock(&adpf_mutex);
		return -1;
	}

	pr_debug("[%s], sid: %d, targetDurationNanos: %ld", __func__, sid, targetDurationNanos);

	sessionList[sid]->targetDurationNanos = targetDurationNanos;
	tgid = sessionList[sid]->tgid;
	mutex_unlock(&adpf_mutex);

	adpf_notify_callback(ADPF_UPDATE_TARGET_WORK_DURATION, sid);

	if (snprintf(log, 256, "%s", "adpf_target") < 0) {
		pr_debug("[%s] snprintf failed!",  __func__);
		return -1;
	}

	_adpf_systrace(tgid ,targetDurationNanos, log);

	return 0;
}

int adpf_report_actual_work_duaration(unsigned int sid,
		struct _ADPF_WORK_DURATION *workDuration, int work_duration_size)
{
	int i = 0, tgid = 0;
	char log[256];
	long ts = 0, wd = 0;

	if (!enable_cpu_timing_hint)
		return 0;

	mutex_lock(&adpf_mutex);
	if (sid >= ADPF_MAX_SESSION || sessionList[sid]->used == SESSION_UNUSED) {
		pr_debug("[%s] sid error: %d", __func__, sid);
		mutex_unlock(&adpf_mutex);
		return -1;
	}

	if (work_duration_size > ADPF_MAX_THREAD) {
		pr_info("[%s] work_duration_size %d exceeds max", __func__, work_duration_size);
		mutex_unlock(&adpf_mutex);
		return -1;
	}

	pr_debug("[%s], sid: %d", __func__, sid);

	tgid = sessionList[sid]->tgid;

	for (i = 0; i < work_duration_size; i++) {
		sessionList[sid]->workDuration[i]->timeStampNanos = workDuration[i].timeStampNanos;
		sessionList[sid]->workDuration[i]->durationNanos = workDuration[i].durationNanos;
		pr_debug("[%s], idx: %d, timeStampNanos: %ld, durationNanos: %ld",
				__func__, i,
				workDuration[i].timeStampNanos, workDuration[i].durationNanos);
		ts = workDuration[i].timeStampNanos;
		wd = workDuration[i].durationNanos;
	}

	sessionList[sid]->sid = sid;
	sessionList[sid]->work_duration_size = work_duration_size;

	mutex_unlock(&adpf_mutex);

	adpf_notify_callback(ADPF_REPORT_ACTUAL_WORK_DURATION, sid);

	if (snprintf(log, 256, "%s", "adpf_timeStamp") < 0) {
		pr_debug("[%s] snprintf failed!",  __func__);
		return -1;
	}

	_adpf_systrace(tgid, ts, log);

	if (snprintf(log, 256, "%s", "adpf_workDuration") < 0) {
		pr_debug("[%s] snprintf failed!",  __func__);
		return -1;
	}

	_adpf_systrace(tgid, wd, log);

	return 0;
}

int adpf_pause(unsigned int sid)
{
	char log[256];
	int tgid = 0;

	if (!enable_cpu_timing_hint)
		return 0;

	mutex_lock(&adpf_mutex);
	if (sid >= ADPF_MAX_SESSION || sessionList[sid]->used == SESSION_UNUSED) {
		pr_debug("[%s] sid error: %d", __func__, sid);
		mutex_unlock(&adpf_mutex);
		return -1;
	}

	tgid = sessionList[sid]->tgid;
	mutex_unlock(&adpf_mutex);

	pr_debug("[%s], sid: %d", __func__, sid);

	adpf_notify_callback(ADPF_PAUSE, sid);

	if (snprintf(log, 256, "%s", "adpf_status") < 0) {
		pr_debug("[%s] snprintf failed!",  __func__);
		return -1;
	}

	_adpf_systrace(tgid, ADPF_PAUSE, log);

	return 0;
}

int adpf_resume(unsigned int sid)
{
	char log[256];
	int tgid = 0;

	if (!enable_cpu_timing_hint)
		return 0;

	mutex_lock(&adpf_mutex);
	if (sid >= ADPF_MAX_SESSION || sessionList[sid]->used == SESSION_UNUSED) {
		pr_debug("[%s] sid error: %d", __func__, sid);
		mutex_unlock(&adpf_mutex);
		return -1;
	}

	tgid = sessionList[sid]->tgid;
	mutex_unlock(&adpf_mutex);

	pr_debug("[%s], sid: %d", __func__, sid);

	adpf_notify_callback(ADPF_RESUME, sid);

	if (snprintf(log, 256, "%s", "adpf_status") < 0) {
		pr_debug("[%s] snprintf failed!",  __func__);
		return -1;
	}

	_adpf_systrace(tgid, ADPF_RESUME, log);

	return 0;
}

int adpf_close(unsigned int sid)
{
	char log[256];
	int tgid = 0;

	if (!enable_cpu_timing_hint)
		return 0;

	mutex_lock(&adpf_mutex);
	if (sid >= ADPF_MAX_SESSION || sessionList[sid]->used == SESSION_UNUSED) {
		pr_debug("[%s] sid error: %d", __func__, sid);
		mutex_unlock(&adpf_mutex);
		return -1;
	}

	pr_debug("[%s], sid: %d", __func__, sid);

	sessionList[sid]->used = SESSION_UNUSED;
	mutex_unlock(&adpf_mutex);

	adpf_notify_callback(ADPF_CLOSE, sid);

	if (snprintf(log, 256, "%s", "adpf_status") < 0) {
		pr_debug("[%s] snprintf failed!",  __func__);
		return -1;
	}

	_adpf_systrace(tgid, ADPF_CLOSE, log);

	return 0;
}

int adpf_sent_hint(unsigned int sid, int hint)
{
	char log[256];
	int tgid = 0;

	if (!enable_cpu_timing_hint)
		return 0;

	mutex_lock(&adpf_mutex);
	if (sid >= ADPF_MAX_SESSION || sessionList[sid]->used == SESSION_UNUSED) {
		pr_debug("[%s] sid error: %d", __func__, sid);
		mutex_unlock(&adpf_mutex);
		return -1;
	}

	pr_debug("[%s], sid: %d, hint: %d", __func__, sid, hint);

	sessionList[sid]->hint = hint;
	tgid = sessionList[sid]->tgid;
	mutex_unlock(&adpf_mutex);

	adpf_notify_callback(ADPF_SENT_HINT, sid);

	if (snprintf(log, 256, "%s", "adpf_status") < 0) {
		pr_debug("[%s] snprintf failed!",  __func__);
		return -1;
	}

	_adpf_systrace(tgid ,ADPF_SENT_HINT, log);

	if (snprintf(log, 256, "%s", "adpf_hint") < 0) {
		pr_debug("[%s] snprintf failed!",  __func__);
		return -1;
	}

	_adpf_systrace(tgid ,hint, log);

	return 0;
}

int adpf_set_threads(unsigned int sid, int *threadIds, int threadIds_size)
{
	char log[256];
	int tgid = 0;

	if (!enable_cpu_timing_hint)
		return 0;

	mutex_lock(&adpf_mutex);
	if (sid >= ADPF_MAX_SESSION || sessionList[sid]->used == SESSION_UNUSED) {
		pr_debug("[%s] sid error: %d", __func__, sid);
		mutex_unlock(&adpf_mutex);
		return -1;
	}

	if (sid >= ADPF_MAX_SESSION) {
		pr_debug("[%s] sid error: %d", __func__, sid);
		mutex_unlock(&adpf_mutex);
		return -1;
	}

	if (threadIds_size > ADPF_MAX_THREAD) {
		pr_info("[%s] threadIds_size %d exceeds max", __func__, threadIds_size);
		mutex_unlock(&adpf_mutex);
		return -1;
	}

	pr_debug("[%s] sid: %d, threads_size: %d", __func__, sid, threadIds_size);

	tgid = sessionList[sid]->tgid;

	if (sessionList[sid] != NULL) {
		memset(sessionList[sid]->threadIds, 0,
			sessionList[sid]->threadIds_size*sizeof(int));
		memcpy(sessionList[sid]->threadIds,
			threadIds, threadIds_size*sizeof(int));
		sessionList[sid]->threadIds_size = threadIds_size;

		pr_debug("[%s] sid: %d, tgid: %d, uid: %d, threadIds_size: %d",
			__func__, sessionList[sid]->sid, sessionList[sid]->tgid,
			sessionList[sid]->uid, sessionList[sid]->threadIds_size);
	}
	mutex_unlock(&adpf_mutex);

	adpf_notify_callback(ADPF_SET_THREADS, sid);

	if (snprintf(log, 256, "%s", "adpf_status") < 0) {
		pr_debug("[%s] snprintf failed!",  __func__);
		return -1;
	}

	_adpf_systrace(tgid, ADPF_SET_THREADS, log);

	return 0;
}

static int __init powerhal_cpu_ctrl_init(void)
{
	int num = 0;
	int cpu;
	int i, j, ret = 0;
	struct proc_dir_entry *lt_dir = NULL;
	struct proc_dir_entry *parent = NULL;
	struct cpufreq_policy *policy;
	struct pentry {
		const char *name;
		const struct proc_ops *fops;
	};
	const struct pentry entries[] = {
		PROC_ENTRY(perfserv_freq),
		PROC_ENTRY(enable_cpu_timing_hint),
	};

	/* Fire has two shared policies. Use the actual hardware maximum, not
	 * a duplicate sorted OPP table or the current thermal limit.
	 */
	if (num_possible_cpus() != CORE_MAX || cpumask_last(cpu_possible_mask) >= CORE_MAX)
		return -ENODEV;

	for_each_possible_cpu(cpu) {
		policy = cpufreq_cpu_get(cpu);
		if (!policy) {
			ret = -ENODEV;
			goto remove_votes;
		}
		if (cpu != cpumask_first(policy->related_cpus)) {
			cpufreq_cpu_put(policy);
			continue;
		}
		policy_max[num] = policy->cpuinfo.max_freq;
		for_each_cpu(i, policy->related_cpus) {
			cpu_mapping_policy[i] = num;
			core_freq_to_set[i].max = policy_max[num];
		}
		ret = freq_qos_add_request(&policy->constraints, &freq_min_request[num],
					   FREQ_QOS_MIN, FREQ_QOS_MIN_DEFAULT_VALUE);
		if (ret >= 0) {
			ret = freq_qos_add_request(&policy->constraints, &freq_max_request[num],
						   FREQ_QOS_MAX, FREQ_QOS_MAX_DEFAULT_VALUE);
			if (ret < 0)
				freq_qos_remove_request(&freq_min_request[num]);
		}
		cpufreq_cpu_put(policy);
		if (ret < 0)
			goto remove_votes;
		num++;
	}

	lt_dir = proc_mkdir("powerhal_cpu_ctrl", parent);
	if (!lt_dir) {
		ret = -ENOMEM;
		goto remove_votes;
	}
	for (i = 0; i < ARRAY_SIZE(entries); i++) {
		if (!proc_create(entries[i].name, 0644, lt_dir, entries[i].fops)) {
			proc_remove(lt_dir);
			ret = -ENOMEM;
			goto remove_votes;
		}
	}

	for (i = 0; i < ADPF_MAX_SESSION; i++) {
		sessionList[i] = &sessions[i];
		for (j = 0; j < ADPF_MAX_THREAD; j++)
			sessionList[i]->workDuration[j] = &durations[i][j];
	}

	powerhal_adpf_create_session_hint_fp = adpf_create_session_hint;
	powerhal_adpf_get_hint_session_preferred_rate_fp = adpf_get_hint_session_preferred_rate;
	powerhal_adpf_update_work_duration_fp = adpf_update_work_duaration;
	powerhal_adpf_report_actual_work_duration_fp = adpf_report_actual_work_duaration;
	powerhal_adpf_pause_fp = adpf_pause;
	powerhal_adpf_resume_fp = adpf_resume;
	powerhal_adpf_close_fp = adpf_close;
	powerhal_adpf_sent_hint_fp = adpf_sent_hint;
	powerhal_adpf_set_threads_fp = adpf_set_threads;
	powerhal_adpf_get_cpu_headroom_fp = adpf_get_cpu_headroom;

	/* Fire manages CCI in fire_cpufreq using the shared VPROC12 rail. */

	return 0;

remove_votes:
	while (num > 0) {
		num--;
		freq_qos_remove_request(&freq_max_request[num]);
		freq_qos_remove_request(&freq_min_request[num]);
	}
	return ret;
}

late_initcall(powerhal_cpu_ctrl_init);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("MediaTek POWERHAL_CPU_CTRL");
MODULE_AUTHOR("MediaTek Inc.");
