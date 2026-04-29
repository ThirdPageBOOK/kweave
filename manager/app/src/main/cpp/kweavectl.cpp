#include <jni.h>
#include <android/log.h>
#include <errno.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <linux/types.h>

#include "comm_protocol.h"

#define LOG_TAG "kweavectl"
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

namespace {

int g_comm_fd = -1;

int ensure_fd() {
    if (g_comm_fd >= 0) {
        return g_comm_fd;
    }

    long fd = syscall(
        __NR_reboot,
        COMM_TRIGGER_MAGIC1,
        COMM_TRIGGER_MAGIC2,
        0,
        0
    );
    if (fd < 0) {
        LOGE("trigger reboot magic failed: %ld errno=%d (%s)", fd, errno, strerror(errno));
        return -errno;
    }

    g_comm_fd = static_cast<int>(fd);
    return g_comm_fd;
}

jint do_add_uid(jint uid, jint flags) {
    int fd = ensure_fd();
    if (fd < 0) {
        return fd;
    }

    struct comm_uid_req req = {};
    req.uid = static_cast<__u32>(uid);
    req.flags = static_cast<__u32>(flags);

    int rc = ioctl(fd, COMM_IOCTL_ADD_UID, &req);
    return rc == 0 ? 0 : -errno;
}

jint do_del_uid(jint uid) {
    int fd = ensure_fd();
    if (fd < 0) {
        return fd;
    }

    struct comm_uid_req req = {};
    req.uid = static_cast<__u32>(uid);
    req.flags = 0;

    int rc = ioctl(fd, COMM_IOCTL_DEL_UID, &req);
    return rc == 0 ? 0 : -errno;
}

jintArray do_get_status(JNIEnv* env) {
    jintArray result = env->NewIntArray(4);
    if (result == nullptr) {
        return nullptr;
    }

    jint values[4] = {0, 0, 0, 0};

    int fd = ensure_fd();
    if (fd < 0) {
        values[0] = fd;
        env->SetIntArrayRegion(result, 0, 4, values);
        return result;
    }

    struct comm_status st = {};
    int rc = ioctl(fd, COMM_IOCTL_GET_STATUS, &st);
    if (rc < 0) {
        values[0] = -errno;
    } else {
        values[0] = static_cast<jint>(st.version);
        values[1] = static_cast<jint>(st.hook_count);
        values[2] = static_cast<jint>(st.uid_count);
        values[3] = static_cast<jint>(st.reserved);
    }

    env->SetIntArrayRegion(result, 0, 4, values);
    return result;
}

extern "C" JNIEXPORT jint JNICALL
Java_io_kweave_manager_Natives_nativeConnect(JNIEnv*, jobject) {
    return ensure_fd();
}

extern "C" JNIEXPORT jint JNICALL
Java_io_kweave_manager_Natives_nativeAddUid(JNIEnv*, jobject, jint uid, jint flags) {
    return do_add_uid(uid, flags);
}

extern "C" JNIEXPORT jint JNICALL
Java_io_kweave_manager_Natives_nativeDelUid(JNIEnv*, jobject, jint uid) {
    return do_del_uid(uid);
}

extern "C" JNIEXPORT jintArray JNICALL
Java_io_kweave_manager_Natives_nativeGetStatus(JNIEnv* env, jobject) {
    return do_get_status(env);
}

}  // namespace
