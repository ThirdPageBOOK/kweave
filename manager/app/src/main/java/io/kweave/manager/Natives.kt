package io.kweave.manager

object Natives {
    init {
        System.loadLibrary("kweavectl")
    }

    external fun nativeConnect(): Int
    external fun nativeAddUid(uid: Int, flags: Int): Int
    external fun nativeDelUid(uid: Int): Int
    external fun nativeGetStatus(): IntArray
}
