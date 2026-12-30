package cn.sdrstudio.app;

import static org.junit.Assert.*;

import java.nio.charset.StandardCharsets;
import org.junit.Test;

/** Mirrors tests/unit/test_provision_codec.c on the firmware side. */
public class ProvisionProtocolTest {
    @Test public void networkPayload() {
        assertArrayEquals("My Phone\nsecret123".getBytes(StandardCharsets.UTF_8), ProvisionProtocol.network("My Phone", "secret123"));
        assertArrayEquals("open\n".getBytes(StandardCharsets.UTF_8), ProvisionProtocol.network("open", ""));
        assertThrows(IllegalArgumentException.class, () -> ProvisionProtocol.network("", "secret123"));
        assertThrows(IllegalArgumentException.class, () -> ProvisionProtocol.network("a\nb", ""));
        assertThrows(IllegalArgumentException.class, () -> ProvisionProtocol.network("name", "short"));
        assertThrows(IllegalArgumentException.class, () -> ProvisionProtocol.network("热点热点热点热点热点热", "secret123"));
    }

    @Test public void statusPayload() {
        ProvisionProtocol.Status status = ProvisionProtocol.status("1\n192.168.43.20\nabcdefgh\nMy Phone".getBytes(StandardCharsets.UTF_8));
        assertTrue(status.connected());
        assertEquals("192.168.43.20", status.ip());
        assertEquals("abcdefgh", status.code());
        assertEquals("My Phone", status.ssid());
        assertFalse(ProvisionProtocol.status("0\n\nabcdefgh\n".getBytes(StandardCharsets.UTF_8)).connected());
        assertThrows(IllegalArgumentException.class, () -> ProvisionProtocol.status(new byte[0]));
    }
}
