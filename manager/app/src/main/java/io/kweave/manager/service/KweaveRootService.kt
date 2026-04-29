package io.kweave.manager.service

import android.content.Intent
import android.os.IBinder
import androidx.annotation.NonNull
import com.topjohnwu.superuser.ipc.RootService
import io.kweave.manager.IKweaveRootService
import io.kweave.manager.Natives

class KweaveRootService : RootService() {
    override fun onBind(@NonNull intent: Intent): IBinder {
        return object : IKweaveRootService.Stub() {
            override fun connect(): Int = Natives.nativeConnect()

            override fun addUid(uid: Int, flags: Int): Int {
                return Natives.nativeAddUid(uid, flags)
            }

            override fun delUid(uid: Int): Int {
                return Natives.nativeDelUid(uid)
            }

            override fun getStatus(): IntArray = Natives.nativeGetStatus()
        }
    }
}
