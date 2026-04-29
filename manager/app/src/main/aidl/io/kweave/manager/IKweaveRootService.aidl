package io.kweave.manager;

interface IKweaveRootService {
    int connect();
    int addUid(int uid, int flags);
    int delUid(int uid);
    int[] getStatus();
}
