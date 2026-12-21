package com.folotoy.aipassportbridge

import android.annotation.SuppressLint
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothGatt
import android.bluetooth.BluetoothGattCallback
import android.bluetooth.BluetoothGattCharacteristic
import android.bluetooth.BluetoothGattDescriptor
import android.bluetooth.BluetoothProfile
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanResult
import android.bluetooth.le.ScanSettings
import android.content.Context
import android.os.Build
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeout
import org.json.JSONObject
import java.util.UUID

class BleBridge(
    private val context: Context,
    private val adapter: BluetoothAdapter,
    private val prefix: String,
    private val onLog: (String) -> Unit,
) {
    companion object {
        val NUS_SERVICE: UUID = UUID.fromString("6e400001-b5a3-f393-e0a9-e50e24dcca9e")
        val NUS_RX: UUID = UUID.fromString("6e400002-b5a3-f393-e0a9-e50e24dcca9e")
        val NUS_TX: UUID = UUID.fromString("6e400003-b5a3-f393-e0a9-e50e24dcca9e")
        val CCCD: UUID = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb")
    }

    private var gatt: BluetoothGatt? = null
    private var rxChar: BluetoothGattCharacteristic? = null
    private var txChar: BluetoothGattCharacteristic? = null
    private var mtuPayload: Int = 20

    @Volatile private var writeDone: CompletableDeferred<Boolean>? = null
    @Volatile private var ackWait: CompletableDeferred<JSONObject>? = null
    @Volatile private var servicesReady: CompletableDeferred<Boolean>? = null
    @Volatile private var connected = false
    private val writeMutex = Mutex()
    private val rxBuf = StringBuilder()

    fun isConnected(): Boolean = connected && gatt != null && rxChar != null

    @SuppressLint("MissingPermission")
    suspend fun connect() {
        close()
        val device = scanForDevice()
        onLog("Connecting ${device.name ?: device.address}")
        val ready = CompletableDeferred<Boolean>()
        servicesReady = ready
        val callback = object : BluetoothGattCallback() {
            override fun onConnectionStateChange(g: BluetoothGatt, status: Int, newState: Int) {
                if (newState == BluetoothProfile.STATE_CONNECTED && status == BluetoothGatt.GATT_SUCCESS) {
                    onLog("Connected, requesting MTU...")
                    g.requestMtu(247)
                } else {
                    connected = false
                    if (newState == BluetoothProfile.STATE_CONNECTED) {
                        onLog("Connection failed (status=$status)")
                        try { g.disconnect() } catch (_: Exception) {}
                    }
                    if (!ready.isCompleted) ready.complete(false)
                    writeDone?.let { if (!it.isCompleted) it.complete(false) }
                    ackWait?.let { if (!it.isCompleted) it.completeExceptionally(RuntimeException("Disconnected")) }
                }
            }
            override fun onMtuChanged(g: BluetoothGatt, mtu: Int, status: Int) {
                if (status == BluetoothGatt.GATT_SUCCESS) {
                    mtuPayload = (mtu - 3).coerceIn(20, 244)
                }
                onLog("MTU payload=$mtuPayload")
                g.discoverServices()
            }
            override fun onServicesDiscovered(g: BluetoothGatt, status: Int) {
                if (status != BluetoothGatt.GATT_SUCCESS) {
                    onLog("Service discovery failed (status=$status)")
                    if (!ready.isCompleted) ready.complete(false)
                    return
                }
                val svc = g.getService(NUS_SERVICE)
                rxChar = svc?.getCharacteristic(NUS_RX)
                txChar = svc?.getCharacteristic(NUS_TX)
                if (rxChar == null) {
                    onLog("NUS RX characteristic not found")
                    if (!ready.isCompleted) ready.complete(false)
                    return
                }
                val tx = txChar
                if (tx != null) {
                    g.setCharacteristicNotification(tx, true)
                    val desc = tx.getDescriptor(CCCD)
                    if (desc != null) {
                        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                            g.writeDescriptor(desc, BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE)
                        } else {
                            @Suppress("DEPRECATION")
                            run {
                                desc.value = BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE
                                g.writeDescriptor(desc)
                            }
                        }
                    }
                }
                if (!ready.isCompleted) ready.complete(true)
            }
            override fun onCharacteristicWrite(g: BluetoothGatt, characteristic: BluetoothGattCharacteristic, status: Int) {
                writeDone?.let { if (!it.isCompleted) it.complete(status == BluetoothGatt.GATT_SUCCESS) }
            }
            @Deprecated("Deprecated in Java")
            override fun onCharacteristicChanged(g: BluetoothGatt, characteristic: BluetoothGattCharacteristic) {
                handleNotify(characteristic.value ?: return)
            }
            override fun onCharacteristicChanged(g: BluetoothGatt, characteristic: BluetoothGattCharacteristic, value: ByteArray) {
                handleNotify(value)
            }
        }
        val g = withContext(Dispatchers.Main) { device.connectGatt(context, false, callback) }
        gatt = g
        val ok = try {
            withTimeout(15000) { ready.await() }
        } catch (e: Exception) {
            try { g.disconnect(); g.close() } catch (_: Exception) {}
            gatt = null
            throw e
        }
        if (!ok) throw RuntimeException("BLE connect/service discovery failed")
        connected = true
        onLog("Ready (NUS)")
    }

    private fun handleNotify(data: ByteArray) {
        val text = String(data, Charsets.UTF_8)
        rxBuf.append(text)
        var nl = rxBuf.indexOf("\n")
        while (nl >= 0) {
            val line = rxBuf.substring(0, nl).trim()
            rxBuf.delete(0, nl + 1)
            if (line.isNotEmpty()) {
                try {
                    val obj = JSONObject(line)
                    if (obj.optString("type") == "config_ack") {
                        ackWait?.let { if (!it.isCompleted) it.complete(obj) }
                    }
                } catch (_: Exception) {
                }
            }
            nl = rxBuf.indexOf("\n")
        }
    }

    @SuppressLint("MissingPermission")
    private suspend fun scanForDevice(): BluetoothDevice {
        adapter.bondedDevices?.firstOrNull { (it.name ?: "").startsWith(prefix) }?.let {
            onLog("Using bonded ${it.name}")
            return it
        }
        val scanner = adapter.bluetoothLeScanner ?: throw RuntimeException("No BLE scanner")
        val found = CompletableDeferred<BluetoothDevice>()
        val cb = object : ScanCallback() {
            override fun onScanResult(callbackType: Int, result: ScanResult) {
                val record = result.scanRecord
                val name = result.device.name ?: record?.deviceName ?: ""
                val uuids = record?.serviceUuids?.map { it.uuid }
                val matchesService = uuids != null &&
                    (uuids.contains(NUS_SERVICE) ||
                        uuids.contains(java.util.UUID.fromString("54524145-4341-5244-0000-000000000000")))
                if ((name.startsWith(prefix) || matchesService) && !found.isCompleted) {
                    found.complete(result.device)
                }
            }
            override fun onScanFailed(errorCode: Int) {
                if (!found.isCompleted) found.completeExceptionally(RuntimeException("Scan failed $errorCode"))
            }
        }
        onLog("Scanning for $prefix* (pair badge in Android Bluetooth first if needed)...")
        val settings = ScanSettings.Builder()
            .setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY)
            .build()
        scanner.startScan(null, settings, cb)
        return try {
            withTimeout(12000) { found.await() }
        } finally {
            try { scanner.stopScan(cb) } catch (_: Exception) {}
        }
    }

    @SuppressLint("MissingPermission")
    suspend fun sendLine(line: String) {
        writeMutex.withLock {
            val g = gatt ?: throw RuntimeException("Not connected")
            val rx = rxChar ?: throw RuntimeException("No RX characteristic")
            val data = (line + "\n").toByteArray(Charsets.UTF_8)
            var offset = 0
            while (offset < data.size) {
                val end = minOf(offset + mtuPayload, data.size)
                val chunk = data.copyOfRange(offset, end)
                val done = CompletableDeferred<Boolean>()
                writeDone = done
                val ok = withContext(Dispatchers.Main) {
                    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                        g.writeCharacteristic(
                            rx, chunk, BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT
                        ) == 0
                    } else {
                        @Suppress("DEPRECATION")
                        run {
                            rx.writeType = BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT
                            rx.value = chunk
                            g.writeCharacteristic(rx)
                        }
                    }
                }
                if (!ok) throw RuntimeException("writeCharacteristic failed")
                val wrote = withTimeout(5000) { done.await() }
                if (!wrote) throw RuntimeException("write status failed")
                offset = end
            }
        }
    }

    suspend fun sendConfigAndWaitAck(line: String): JSONObject {
        val wait = CompletableDeferred<JSONObject>()
        ackWait = wait
        return try {
            sendLine(line)
            withTimeout(10000) { wait.await() }
        } finally {
            ackWait = null
        }
    }

    @SuppressLint("MissingPermission")
    fun close() {
        connected = false
        try { gatt?.disconnect() } catch (_: Exception) {}
        try { gatt?.close() } catch (_: Exception) {}
        gatt = null
        rxChar = null
        txChar = null
        rxBuf.setLength(0)
    }
}
