package io.kweave.manager

import android.content.ComponentName
import android.content.Intent
import android.content.ServiceConnection
import android.content.pm.ApplicationInfo
import android.content.pm.PackageManager
import android.os.Build
import android.os.Bundle
import android.os.IBinder
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.Checkbox
import androidx.compose.material3.FilterChip
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshots.SnapshotStateList
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import com.topjohnwu.superuser.Shell
import com.topjohnwu.superuser.ipc.RootService
import io.kweave.manager.service.KweaveRootService
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.suspendCancellableCoroutine
import kotlinx.coroutines.withContext
import kotlin.coroutines.resume

class MainActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContent {
            MaterialTheme {
                ManagerApp()
            }
        }
    }
}

private data class RootHandle(
    val binder: IKweaveRootService,
    val connection: ServiceConnection,
)

private data class InstalledApp(
    val label: String,
    val packageName: String,
    val uid: Int,
    val isSystem: Boolean,
)

private data class FlagPreset(
    val label: String,
    val value: String,
)

private val FLAG_PRESETS = listOf(
    FlagPreset("隐藏开", "1"),
    FlagPreset("关闭", "0"),
    FlagPreset("0x1", "0x1"),
)

@Composable
private fun ManagerApp() {
    val scope = rememberCoroutineScope()
    val context = androidx.compose.ui.platform.LocalContext.current

    val apps = remember { mutableStateListOf<InstalledApp>() }
    var packageName by remember { mutableStateOf("") }
    var uidInput by remember { mutableStateOf("") }
    var searchQuery by remember { mutableStateOf("") }
    var flagsInput by remember { mutableStateOf("1") }
    var showAdvancedFlags by remember { mutableStateOf(false) }
    var lastStatus by remember { mutableStateOf("未查询") }
    var lastLog by remember { mutableStateOf("等待操作") }
    var busy by remember { mutableStateOf(false) }
    var loadingApps by remember { mutableStateOf(false) }
    var lastFd by remember { mutableIntStateOf(-1) }

    LaunchedEffect(Unit) {
        loadingApps = true
        apps.loadInstalledApps(context.packageManager)
        loadingApps = false
    }

    fun launchAction(block: suspend () -> Unit) {
        scope.launch {
            busy = true
            try {
                block()
            } catch (t: Throwable) {
                lastLog = "失败: ${t.message ?: t.javaClass.simpleName}"
            } finally {
                busy = false
            }
        }
    }

    val filteredApps = apps.filter { app ->
        if (searchQuery.isBlank()) {
            true
        } else {
            val query = searchQuery.trim().lowercase()
            app.label.lowercase().contains(query) || app.packageName.lowercase().contains(query)
        }
    }.sortedWith(compareBy<InstalledApp> { it.isSystem }.thenBy { it.label.lowercase() })

    Scaffold { padding ->
        Column(
            modifier = Modifier
                .fillMaxSize()
                .padding(padding)
                .padding(16.dp)
                .verticalScroll(rememberScrollState()),
            verticalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            Text("kweave Manager", style = MaterialTheme.typography.headlineMedium)
            Text(
                "这个 APK 通过 root service 在同一个 root 进程里完成 trigger + ioctl，和当前内核协议对齐。",
                style = MaterialTheme.typography.bodyMedium,
            )

            Card(modifier = Modifier.fillMaxWidth()) {
                Column(
                    modifier = Modifier.padding(16.dp),
                    verticalArrangement = Arrangement.spacedBy(10.dp),
                ) {
                    OutlinedTextField(
                        value = packageName,
                        onValueChange = { packageName = it.trim() },
                        modifier = Modifier.fillMaxWidth(),
                        label = { Text("包名") },
                        singleLine = true,
                    )

                    Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                        Button(
                            enabled = !busy && packageName.isNotBlank(),
                            onClick = {
                                launchAction {
                                    val uid = resolveUid(packageName, context.packageManager)
                                    if (uid == null) {
                                        lastLog = "未找到包名: $packageName"
                                    } else {
                                        uidInput = uid.toString()
                                        lastLog = "已解析 UID: $uid"
                                    }
                                }
                            },
                        ) {
                            Text("解析 UID")
                        }

                        Button(
                            enabled = !busy,
                            onClick = {
                                launchAction {
                                    withRootService(context) { service ->
                                        lastFd = service.connect()
                                        lastLog = "connect 返回: $lastFd"
                                    }
                                }
                            },
                        ) {
                            Text("连接内核")
                        }
                    }
                }
            }

            Card(modifier = Modifier.fillMaxWidth()) {
                Column(
                    modifier = Modifier.padding(16.dp),
                    verticalArrangement = Arrangement.spacedBy(10.dp),
                ) {
                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.SpaceBetween,
                    ) {
                        Text("应用列表", style = MaterialTheme.typography.titleMedium)
                        Button(
                            enabled = !busy && !loadingApps,
                            onClick = {
                                scope.launch {
                                    loadingApps = true
                                    apps.loadInstalledApps(context.packageManager)
                                    loadingApps = false
                                    lastLog = "应用列表已刷新"
                                }
                            },
                        ) {
                            Text("刷新")
                        }
                    }

                    OutlinedTextField(
                        value = searchQuery,
                        onValueChange = { searchQuery = it },
                        modifier = Modifier.fillMaxWidth(),
                        label = { Text("搜索应用") },
                        singleLine = true,
                    )

                    when {
                        loadingApps -> {
                            Box(modifier = Modifier.fillMaxWidth()) {
                                CircularProgressIndicator()
                            }
                        }

                        filteredApps.isEmpty() -> {
                            Text("没有匹配的应用")
                        }

                        else -> {
                            filteredApps.take(30).forEach { app ->
                                AppRow(
                                    app = app,
                                    busy = busy,
                                    onSelect = {
                                        packageName = app.packageName
                                        uidInput = app.uid.toString()
                                        lastLog = "已选中 ${app.packageName} (uid=${app.uid})"
                                    },
                                    onAdd = {
                                        launchAction {
                                            val flags = if (showAdvancedFlags) parseInt(flagsInput) else 1
                                            withRootService(context) { service ->
                                                val rc = service.addUid(app.uid, flags)
                                                packageName = app.packageName
                                                uidInput = app.uid.toString()
                                                lastLog = "ADD_UID(${app.packageName}, uid=${app.uid}, flags=$flags) -> $rc"
                                            }
                                        }
                                    },
                                    onDel = {
                                        launchAction {
                                            withRootService(context) { service ->
                                                val rc = service.delUid(app.uid)
                                                packageName = app.packageName
                                                uidInput = app.uid.toString()
                                                lastLog = "DEL_UID(${app.packageName}, uid=${app.uid}) -> $rc"
                                            }
                                        }
                                    },
                                )
                            }
                        }
                    }
                }
            }

            Card(modifier = Modifier.fillMaxWidth()) {
                Column(
                    modifier = Modifier.padding(16.dp),
                    verticalArrangement = Arrangement.spacedBy(10.dp),
                ) {
                    OutlinedTextField(
                        value = uidInput,
                        onValueChange = { uidInput = it.filter { ch -> ch.isDigit() } },
                        modifier = Modifier.fillMaxWidth(),
                        label = { Text("目标 UID") },
                        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
                        singleLine = true,
                    )

                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        Checkbox(
                            checked = showAdvancedFlags,
                            onCheckedChange = { showAdvancedFlags = it },
                        )
                        Text("显示高级 flags 选项", style = MaterialTheme.typography.bodyMedium)
                    }

                    if (showAdvancedFlags) {
                        OutlinedTextField(
                            value = flagsInput,
                            onValueChange = { flagsInput = it.trim() },
                            modifier = Modifier.fillMaxWidth(),
                            label = { Text("flags（支持 1 或 0x1）") },
                            singleLine = true,
                        )

                        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            FLAG_PRESETS.forEach { preset ->
                                FilterChip(
                                    selected = flagsInput == preset.value,
                                    onClick = { flagsInput = preset.value },
                                    label = { Text(preset.label) },
                                )
                            }
                        }
                    }

                    Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                        Button(
                            enabled = !busy && uidInput.isNotBlank(),
                            onClick = {
                                launchAction {
                                    val uid = uidInput.toInt()
                                    val flags = if (showAdvancedFlags) parseInt(flagsInput) else 1
                                    withRootService(context) { service ->
                                        val rc = service.addUid(uid, flags)
                                        lastLog = "ADD_UID(uid=$uid, flags=$flags) -> $rc"
                                    }
                                }
                            },
                        ) {
                            Text("添加 UID")
                        }

                        Button(
                            enabled = !busy && uidInput.isNotBlank(),
                            onClick = {
                                launchAction {
                                    val uid = uidInput.toInt()
                                    withRootService(context) { service ->
                                        val rc = service.delUid(uid)
                                        lastLog = "DEL_UID(uid=$uid) -> $rc"
                                    }
                                }
                            },
                        ) {
                            Text("删除 UID")
                        }
                    }

                    Button(
                        enabled = !busy,
                        onClick = {
                            launchAction {
                                withRootService(context) { service ->
                                    val status = service.getStatus()
                                    lastStatus = status.joinToString(
                                        prefix = "version=",
                                        separator = ", ",
                                    ) { it.toString() }
                                    lastLog = "GET_STATUS 完成"
                                }
                            }
                        },
                    ) {
                        Text("读取状态")
                    }
                }
            }

            Card(modifier = Modifier.fillMaxWidth()) {
                Column(
                    modifier = Modifier.padding(16.dp),
                    verticalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    Text("最近连接 fd: $lastFd")
                    Text("状态: $lastStatus")
                    Spacer(modifier = Modifier.height(8.dp))
                    Text("日志")
                    Text(lastLog, style = MaterialTheme.typography.bodyMedium)
                }
            }
        }
    }
}

@Composable
private fun AppRow(
    app: InstalledApp,
    busy: Boolean,
    onSelect: () -> Unit,
    onAdd: () -> Unit,
    onDel: () -> Unit,
) {
    Card(
        modifier = Modifier
            .fillMaxWidth()
            .clickable(onClick = onSelect),
    ) {
        Column(
            modifier = Modifier.padding(12.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            Text(app.label, style = MaterialTheme.typography.titleSmall)
            Text(app.packageName, style = MaterialTheme.typography.bodyMedium)
            Text(
                "uid=${app.uid}" + if (app.isSystem) " · system" else "",
                style = MaterialTheme.typography.bodySmall,
            )
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Button(enabled = !busy, onClick = onSelect) {
                    Text("选中")
                }
                Button(enabled = !busy, onClick = onAdd) {
                    Text("添加")
                }
                Button(enabled = !busy, onClick = onDel) {
                    Text("删除")
                }
            }
        }
    }
}

private suspend fun withRootService(
    context: android.content.Context,
    block: suspend (IKweaveRootService) -> Unit,
) {
    val handle = bindRootService(context)
    try {
        withContext(Dispatchers.IO) {
            block(handle.binder)
        }
    } finally {
        runCatching { context.unbindService(handle.connection) }
        RootService.stop(Intent(context, KweaveRootService::class.java))
    }
}

private suspend fun bindRootService(context: android.content.Context): RootHandle =
    suspendCancellableCoroutine { cont ->
        val connection = object : ServiceConnection {
            override fun onServiceConnected(name: ComponentName?, service: IBinder?) {
                cont.resume(
                    RootHandle(
                        binder = IKweaveRootService.Stub.asInterface(service),
                        connection = this,
                    ),
                )
            }

            override fun onServiceDisconnected(name: ComponentName?) = Unit
        }

        val intent = Intent(context, KweaveRootService::class.java)
        val task = RootService.bindOrTask(intent, Shell.EXECUTOR, connection)
        if (task == null) {
            cont.resumeWith(Result.failure(IllegalStateException("RootService bind task is null")))
            return@suspendCancellableCoroutine
        }

        try {
            Shell.getShell().execTask(task)
        } catch (t: Throwable) {
            cont.resumeWith(Result.failure(IllegalStateException("Root shell unavailable", t)))
        }
    }

private fun resolveUid(packageName: String, pm: PackageManager): Int? {
    return runCatching {
        val appInfo = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            pm.getApplicationInfo(
                packageName,
                PackageManager.ApplicationInfoFlags.of(0L),
            )
        } else {
            @Suppress("DEPRECATION")
            pm.getApplicationInfo(packageName, 0)
        }
        appInfo.uid
    }.getOrNull()
}

private fun parseInt(raw: String): Int {
    val value = raw.trim()
    return when {
        value.startsWith("0x", ignoreCase = true) -> value.substring(2).toInt(16)
        value.isEmpty() -> 0
        else -> value.toInt()
    }
}

private suspend fun SnapshotStateList<InstalledApp>.loadInstalledApps(pm: PackageManager) {
    val loaded = withContext(Dispatchers.IO) {
        val packages = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            pm.getInstalledApplications(PackageManager.ApplicationInfoFlags.of(0L))
        } else {
            @Suppress("DEPRECATION")
            pm.getInstalledApplications(0)
        }

        packages.map { info ->
            InstalledApp(
                label = pm.getApplicationLabel(info).toString(),
                packageName = info.packageName,
                uid = info.uid,
                isSystem = (info.flags and ApplicationInfo.FLAG_SYSTEM) != 0,
            )
        }
    }

    clear()
    addAll(loaded)
}
