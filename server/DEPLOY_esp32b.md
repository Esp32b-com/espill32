# Move the image server to esp32b.com

1. Copy the new server (Mac):   scp apod_server.py root@YOUR_SERVER:/opt/pills/apod_server.py
2. Delete the old picture pool (it may hold copyrighted images from before the filter). Find the folder first:
   systemctl cat apod | grep -i "WorkingDirectory\|APOD_POOL"     # pool folder = APOD_POOL, or "pool" inside WorkingDirectory
   rm -f <that folder>/*.bin
3. On the server:
   systemctl restart apod && sleep 3 && curl -s http://127.0.0.1:8765/pills/health      # -> ok
4. Add the proxy to the esp32b.com vhost (same block as your other vhosts):
   cp /usr/local/lsws/conf/vhosts/esp32b.com/vhost.conf /usr/local/lsws/conf/vhosts/esp32b.com/vhost.conf.bak
   cat >> /usr/local/lsws/conf/vhosts/esp32b.com/vhost.conf <<'EOT'

   extprocessor apod {
     type                    proxy
     address                 127.0.0.1:8765
     maxConns                10
     pcKeepAliveTimeout      60
     initTimeout             60
     retryTimeout            0
     respBuffer              0
   }

   context /pills/ {
     type                    proxy
     handler                 apod
     addDefaultCharset       off
   }
   EOT
   /usr/local/lsws/bin/lswsctrl restart
5. Test:  curl -s https://esp32b.com/pills/health ; curl -s https://esp32b.com/pills/apod.bin | wc -c    # ok / 10000
