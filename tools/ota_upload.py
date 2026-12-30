#!/usr/bin/env python3
"""Send a signed firmware image to the device over the network.

usage: ota_upload.py DEVICE_IP build/esp32_sdr_modem.bin
The access code (shown on the device screen) is read from SDR_ACCESS_CODE or
prompted for, so that it does not end up in the shell history.
"""
import getpass
import http.client
import os
import pathlib
import sys


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    host, image = sys.argv[1], pathlib.Path(sys.argv[2]).read_bytes()
    code = os.environ.get('SDR_ACCESS_CODE') or getpass.getpass('Access code: ')
    connection = http.client.HTTPConnection(host, timeout=60)
    try:
        connection.request('POST', '/api/ota', body=image, headers={
            'Authorization': 'Bearer ' + code.strip().lower(),
            'Content-Type': 'application/octet-stream'})
        reply = connection.getresponse()
        print(reply.status, reply.read(512).decode('utf-8', 'replace'))
        sys.exit(0 if reply.status == 200 else 1)
    except OSError as error:
        sys.exit(f'Upload failed: {error}. A rejected request may close the connection early; '
                 'check the access code and the device log.')
    finally:
        connection.close()


if __name__ == '__main__':
    main()
