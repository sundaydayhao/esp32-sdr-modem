package cn.sdrstudio.app;

import java.nio.charset.StandardCharsets;

/** Payloads of the device's Bluetooth provisioning service (docs/API.md). */
final class ProvisionProtocol {
    record Status(boolean connected, String ip, String code, String ssid) {}

    /** "ssid\npassword". An open network has an empty password. */
    static byte[] network(String ssid, String password) {
        if (ssid.isEmpty() || ssid.indexOf('\n') >= 0 || ssid.getBytes(StandardCharsets.UTF_8).length > 32)
            throw new IllegalArgumentException("热点名称为 1 至 32 字节");
        int length = password.getBytes(StandardCharsets.UTF_8).length;
        if (length != 0 && (length < 8 || length > 63))
            throw new IllegalArgumentException("热点密码为 8 至 63 个字符，开放网络请留空");
        return (ssid + "\n" + password).getBytes(StandardCharsets.UTF_8);
    }

    /** "connected\nip\naccess_code\nssid"; the SSID is last and taken verbatim. */
    static Status status(byte[] value) {
        String[] part = new String(value, StandardCharsets.UTF_8).split("\n", 4);
        if (part.length != 4) throw new IllegalArgumentException("设备蓝牙状态格式无效");
        return new Status("1".equals(part[0]), part[1], part[2], part[3]);
    }
}
