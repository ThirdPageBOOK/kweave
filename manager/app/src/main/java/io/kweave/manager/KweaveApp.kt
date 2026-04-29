package io.kweave.manager

import android.app.Application
import com.topjohnwu.superuser.Shell

class KweaveApp : Application() {
    override fun onCreate() {
        super.onCreate()
        Shell.enableVerboseLogging = BuildConfig.DEBUG
        Shell.setDefaultBuilder(
            Shell.Builder.create().setFlags(Shell.FLAG_MOUNT_MASTER),
        )
    }
}
