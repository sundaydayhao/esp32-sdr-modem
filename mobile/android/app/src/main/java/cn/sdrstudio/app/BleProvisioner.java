package cn.sdrstudio.app;

import android.annotation.SuppressLint;
import android.bluetooth.*;
import android.bluetooth.le.*;
import android.content.*;
import android.os.*;
import java.util.Collections;
import java.util.UUID;

/**
 * Finds the device over Bluetooth LE, pairs with the passkey on its screen,
 * optionally sends it a Wi-Fi network, then waits for its address and access
 * code. One-shot; every method and callback runs on the main thread. The caller
 * holds the Bluetooth permissions.
 */
@SuppressLint("MissingPermission")
final class BleProvisioner {
    interface Listener {
        void progress(String message);
        void done(String ip, String code);
        void failed(String message);
    }

    private static UUID uuid(int n) { return UUID.fromString("7d1a000" + n + "-5d52-4c5e-9a2b-53647250726f"); }
    private static final UUID SERVICE = uuid(1), NETWORK = uuid(2), STATUS = uuid(3);

    private final Context context;
    private final Listener listener;
    private final String ssid;
    private final byte[] network; // null: only ask for the current address
    private final Handler main = new Handler(Looper.getMainLooper());
    private BluetoothLeScanner scanner;
    private BluetoothGatt gatt;
    private boolean finished, scanning, discovering, bondReceiver;

    BleProvisioner(Context context, String ssid, String password, Listener listener) {
        this.context = context.getApplicationContext();
        this.listener = listener;
        this.ssid = ssid;
        network = ssid.isEmpty() ? null : ProvisionProtocol.network(ssid, password);
    }

    void start() {
        BluetoothManager manager = context.getSystemService(BluetoothManager.class);
        BluetoothAdapter adapter = manager == null ? null : manager.getAdapter();
        if (adapter == null || !adapter.isEnabled()) { fail("请先打开手机蓝牙"); return; }
        scanner = adapter.getBluetoothLeScanner();
        listener.progress("正在搜索设备…");
        scanning = true;
        scanner.startScan(
            Collections.singletonList(new ScanFilter.Builder().setServiceUuid(new ParcelUuid(SERVICE)).build()),
            new ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build(), scan);
        main.postDelayed(() -> fail("没有完成蓝牙联网，请靠近设备后重试"), 90000);
    }

    void cancel() {
        finished = true;
        main.removeCallbacksAndMessages(null);
        stopScan();
        if (bondReceiver) { context.unregisterReceiver(bond); bondReceiver = false; }
        if (gatt != null) { gatt.disconnect(); gatt.close(); gatt = null; }
    }

    private void stopScan() {
        if (scanning) { scanning = false; scanner.stopScan(scan); }
    }

    private void fail(String message) {
        if (finished) return;
        cancel();
        listener.failed(message);
    }

    private final ScanCallback scan = new ScanCallback() {
        @Override public void onScanResult(int type, ScanResult result) {
            main.post(() -> {
                if (finished || !scanning) return;
                stopScan();
                listener.progress("正在连接设备…");
                gatt = result.getDevice().connectGatt(context, false, callback, BluetoothDevice.TRANSPORT_LE);
            });
        }
        @Override public void onScanFailed(int error) { main.post(() -> fail("蓝牙搜索失败：" + error)); }
    };

    private final BroadcastReceiver bond = new BroadcastReceiver() {
        @Override public void onReceive(Context c, Intent intent) {
            BluetoothDevice device = intent.getParcelableExtra(BluetoothDevice.EXTRA_DEVICE);
            if (finished || gatt == null || device == null || !device.equals(gatt.getDevice())) return;
            int state = intent.getIntExtra(BluetoothDevice.EXTRA_BOND_STATE, BluetoothDevice.BOND_NONE);
            int before = intent.getIntExtra(BluetoothDevice.EXTRA_PREVIOUS_BOND_STATE, BluetoothDevice.BOND_NONE);
            if (state == BluetoothDevice.BOND_BONDED) discover();
            else if (state == BluetoothDevice.BOND_NONE && before == BluetoothDevice.BOND_BONDING)
                fail("蓝牙配对失败，请核对设备屏幕上的配对码");
        }
    };

    private void discover() {
        if (finished || gatt == null || discovering) return;
        discovering = true;
        gatt.discoverServices();
    }

    private BluetoothGattCharacteristic characteristic(UUID id) {
        BluetoothGattService service = gatt == null ? null : gatt.getService(SERVICE);
        return service == null ? null : service.getCharacteristic(id);
    }

    @SuppressWarnings("deprecation") // the replacements need API 33; minSdk is 26
    private void write() {
        BluetoothGattCharacteristic target = characteristic(NETWORK);
        if (target == null) { fail("设备固件不支持蓝牙联网"); return; }
        listener.progress("正在发送热点信息…");
        target.setValue(network);
        if (!gatt.writeCharacteristic(target)) fail("蓝牙发送失败");
    }

    private void poll() {
        if (finished || gatt == null) return;
        BluetoothGattCharacteristic status = characteristic(STATUS);
        if (status == null) fail("设备固件不支持蓝牙联网");
        else if (!gatt.readCharacteristic(status)) fail("蓝牙读取失败");
    }

    private void received(byte[] value) {
        if (finished) return;
        try {
            ProvisionProtocol.Status status = ProvisionProtocol.status(value);
            if (status.connected() && (network == null || status.ssid().equals(ssid))) {
                cancel();
                listener.done(status.ip(), status.code());
            } else if (network == null && status.ssid().isEmpty()) {
                fail("设备还没有保存网络，请填写热点名称和密码");
            } else {
                listener.progress("设备正在连接 " + status.ssid() + "…（请确认手机热点已开启）");
                main.postDelayed(this::poll, 1500);
            }
        } catch (IllegalArgumentException e) { fail(e.getMessage()); }
    }

    private final BluetoothGattCallback callback = new BluetoothGattCallback() {
        @Override public void onConnectionStateChange(BluetoothGatt g, int status, int state) {
            main.post(() -> {
                if (finished) return;
                if (status != BluetoothGatt.GATT_SUCCESS || state != BluetoothProfile.STATE_CONNECTED) {
                    fail("蓝牙连接断开（" + status + "）");
                } else if (!g.requestMtu(247)) fail("蓝牙连接失败");
            });
        }
        @Override public void onMtuChanged(BluetoothGatt g, int mtu, int status) {
            main.post(() -> {
                if (finished) return;
                if (g.getDevice().getBondState() == BluetoothDevice.BOND_BONDED) { discover(); return; }
                listener.progress("请在手机上输入设备屏幕显示的配对码");
                context.registerReceiver(bond, new IntentFilter(BluetoothDevice.ACTION_BOND_STATE_CHANGED));
                bondReceiver = true;
                if (g.getDevice().getBondState() == BluetoothDevice.BOND_NONE && !g.getDevice().createBond())
                    fail("无法开始蓝牙配对");
            });
        }
        @Override public void onServicesDiscovered(BluetoothGatt g, int status) {
            main.post(() -> {
                if (finished) return;
                if (status != BluetoothGatt.GATT_SUCCESS) fail("读取设备服务失败");
                else if (network != null) write();
                else poll();
            });
        }
        @Override public void onCharacteristicWrite(BluetoothGatt g, BluetoothGattCharacteristic c, int status) {
            main.post(() -> {
                if (finished) return;
                if (status != BluetoothGatt.GATT_SUCCESS)
                    fail("设备拒绝了热点信息（" + status + "）；若反复失败，请在手机蓝牙设置中忽略该设备后重试");
                else main.postDelayed(BleProvisioner.this::poll, 1500);
            });
        }
        // API 33+ calls this form; older releases call the two-argument one below.
        @Override public void onCharacteristicRead(BluetoothGatt g, BluetoothGattCharacteristic c, byte[] value, int status) {
            byte[] copy = value.clone();
            main.post(() -> { if (status != BluetoothGatt.GATT_SUCCESS) fail("读取设备状态失败（" + status + "）"); else received(copy); });
        }
        @SuppressWarnings("deprecation")
        @Override public void onCharacteristicRead(BluetoothGatt g, BluetoothGattCharacteristic c, int status) {
            if (Build.VERSION.SDK_INT >= 33) return;
            byte[] copy = c.getValue() == null ? new byte[0] : c.getValue().clone();
            main.post(() -> { if (status != BluetoothGatt.GATT_SUCCESS) fail("读取设备状态失败（" + status + "）"); else received(copy); });
        }
    };
}
