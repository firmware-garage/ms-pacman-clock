/*
  NTP reachability test for the Pac-Man clock rebuild
  ---------------------------------------------------
  Board:  any ESP32 dev board (Arduino-ESP32 core 2.x or 3.x)
  Serial: 115200 baud

  What it checks, in order:
    1. Is "Student" visible, how strong, and is it really open?
    2. Does the ESP32 get an IP, gateway and DNS from DHCP?
    3. Does DNS resolve public hostnames?
    4. Raw NTP (UDP 123) to the gateway and DNS server (local time servers)
    5. Raw NTP to four public pools, each tested on its own
    6. HTTP Date: header fallback (TCP 80), for when UDP 123 is blocked
    7. The real stack the clock will use: configTzTime() + getLocalTime()
  Then it prints a verdict, shuts WiFi off (connect, sync, disconnect),
  and keeps printing local time so you can watch it run offline.

  Nothing is written to any RTC. No credentials are stored.
*/

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <time.h>

const char*    WIFI_SSID   = "Student";                   // open network, no password
const char*    TZ_CENTRAL  = "CST6CDT,M3.2.0,M11.1.0";    // US Central with DST rules
const uint32_t NTP_TO_UNIX = 2208988800UL;               // seconds from 1900 to 1970
const uint16_t LOCAL_PORT  = 2390;

const char* PUBLIC_SERVERS[] = {
  "pool.ntp.org",
  "time.google.com",
  "time.cloudflare.com",
  "time.nist.gov"
};
const int NUM_PUBLIC = sizeof(PUBLIC_SERVERS) / sizeof(PUBLIC_SERVERS[0]);

WiFiUDP udp;

bool      stackOK   = false;
bool      httpOK    = false;
bool      publicOK  = false;
bool      localOK   = false;
IPAddress localNtp;

// ---------------------------------------------------------------- helpers

void printUtc(time_t t) {
  struct tm tmv;
  gmtime_r(&t, &tmv);
  char buf[32];
  strftime(buf, sizeof buf, "%Y-%m-%d %H:%M:%S UTC", &tmv);
  Serial.print(buf);
}

void drainUdp() {
  // Throw away any stale replies so a late answer from one server
  // can't be credited to the next one.
  while (udp.parsePacket() > 0) {
    while (udp.available()) udp.read();
  }
}

// Send one SNTP client request and wait up to 2 s for a valid reply.
bool ntpQuery(const char* label, IPAddress server) {
  Serial.printf("  %-22s %-15s ", label, server.toString().c_str());

  uint8_t pkt[48] = {0};
  pkt[0] = 0x23;  // LI = 0, Version = 4, Mode = 3 (client)

  drainUdp();
  uint32_t t0 = millis();
  if (!udp.beginPacket(server, 123)) {
    Serial.println("FAIL (beginPacket)");
    return false;
  }
  udp.write(pkt, sizeof pkt);
  if (!udp.endPacket()) {
    Serial.println("FAIL (send)");
    return false;
  }

  while (millis() - t0 < 2000) {
    int len = udp.parsePacket();
    if (len >= 48 && udp.remoteIP() == server) {
      udp.read(pkt, 48);
      uint32_t rtt     = millis() - t0;
      uint8_t  mode    = pkt[0] & 0x07;
      uint8_t  stratum = pkt[1];
      if (mode != 4 || stratum == 0) {
        // stratum 0 in a reply is a kiss-of-death (rate limit / deny)
        Serial.printf("FAIL (bad reply: mode %u, stratum %u)\n", mode, stratum);
        return false;
      }
      // Transmit timestamp, seconds field, big-endian, bytes 40-43
      uint32_t secs = ((uint32_t)pkt[40] << 24) | ((uint32_t)pkt[41] << 16) |
                      ((uint32_t)pkt[42] << 8)  |  (uint32_t)pkt[43];
      time_t unixT = (time_t)(secs - NTP_TO_UNIX);
      Serial.printf("OK  stratum %u, %lu ms, ", stratum, (unsigned long)rtt);
      printUtc(unixT);
      Serial.println();
      return true;
    } else if (len > 0) {
      while (udp.available()) udp.read();  // not ours, discard
    }
    delay(10);
  }
  Serial.println("FAIL (timeout, no reply in 2 s)");
  return false;
}

bool resolve(const char* host, IPAddress& ip) {
  if (WiFi.hostByName(host, ip) == 1 && ip != IPAddress(0, 0, 0, 0)) {
    return true;
  }
  Serial.printf("  %-22s DNS lookup FAILED\n", host);
  return false;
}

// Fallback time source: the Date: header of any plain HTTP response.
bool httpDate() {
  Serial.print("  HEAD http://example.com  ");
  WiFiClient c;
  if (!c.connect("example.com", 80, 5000)) {
    Serial.println("FAIL (no TCP connection on port 80)");
    return false;
  }
  c.print("HEAD / HTTP/1.1\r\nHost: example.com\r\nConnection: close\r\n\r\n");

  uint32_t t0 = millis();
  while (millis() - t0 < 5000) {
    if (c.available()) {
      String line = c.readStringUntil('\n');
      line.trim();
      if (line.length() == 0) break;  // end of headers
      if (line.length() > 5 && line.substring(0, 5).equalsIgnoreCase("Date:")) {
        Serial.printf("OK  %s\n", line.c_str());
        c.stop();
        return true;
      }
    } else if (!c.connected()) {
      break;
    } else {
      delay(10);
    }
  }
  c.stop();
  Serial.println("FAIL (connected, but no Date: header)");
  return false;
}

// The path the finished clock will actually use.
bool sntpStack() {
  Serial.print("  configTzTime + getLocalTime  ");
  configTzTime(TZ_CENTRAL, "pool.ntp.org", "time.google.com", "time.nist.gov");
  struct tm lt;
  if (getLocalTime(&lt, 15000)) {
    char buf[48];
    strftime(buf, sizeof buf, "%a %Y-%m-%d %I:%M:%S %p %Z", &lt);
    Serial.printf("OK  %s\n", buf);
    return true;
  }
  Serial.println("FAIL (no sync in 15 s)");
  return false;
}

// ------------------------------------------------------------------ setup

void setup() {
  Serial.begin(115200);
  delay(1500);
  Serial.println();
  Serial.println("=== NTP reachability test ===");

  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  delay(100);

  // 1. Scan
  Serial.println("\n[1] Scanning...");
  int n = WiFi.scanNetworks();
  bool seen = false;
  for (int i = 0; i < n; i++) {
    if (WiFi.SSID(i) == WIFI_SSID) {
      seen = true;
      Serial.printf("  Found \"%s\"  RSSI %d dBm  ch %d  BSSID %s  %s\n",
                    WIFI_SSID, WiFi.RSSI(i), WiFi.channel(i),
                    WiFi.BSSIDstr(i).c_str(),
                    WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? "OPEN" : "ENCRYPTED (not open!)");
    }
  }
  WiFi.scanDelete();
  if (!seen) {
    Serial.println("  \"Student\" not found. Stopping.");
    return;
  }

  // 2. Connect
  Serial.printf("\n[2] Connecting to \"%s\"", WIFI_SSID);
  WiFi.begin(WIFI_SSID);
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000) {
    delay(250);
    Serial.print('.');
  }
  Serial.println();
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("  FAIL: no association / no DHCP lease in 20 s. Stopping.");
    return;
  }
  Serial.printf("  Connected in %lu ms\n", (unsigned long)(millis() - t0));
  Serial.printf("  IP       %s\n", WiFi.localIP().toString().c_str());
  Serial.printf("  Gateway  %s\n", WiFi.gatewayIP().toString().c_str());
  Serial.printf("  Subnet   %s\n", WiFi.subnetMask().toString().c_str());
  Serial.printf("  DNS 1    %s\n", WiFi.dnsIP(0).toString().c_str());
  Serial.printf("  DNS 2    %s\n", WiFi.dnsIP(1).toString().c_str());
  Serial.printf("  RSSI     %d dBm\n", WiFi.RSSI());
  Serial.printf("  MAC      %s   (give IT this if they ever ask)\n", WiFi.macAddress().c_str());

  udp.begin(LOCAL_PORT);

  // 3 + 4. Local time servers
  Serial.println("\n[3] Local NTP (gateway / DNS server)");
  if (ntpQuery("Gateway", WiFi.gatewayIP())) {
    localOK = true;
    localNtp = WiFi.gatewayIP();
  }
  if (WiFi.dnsIP(0) != WiFi.gatewayIP() && WiFi.dnsIP(0) != IPAddress(0, 0, 0, 0)) {
    if (ntpQuery("DNS server", WiFi.dnsIP(0)) && !localOK) {
      localOK = true;
      localNtp = WiFi.dnsIP(0);
    }
  }

  // 5. Public pools
  Serial.println("\n[4] Public NTP (UDP 123)");
  for (int i = 0; i < NUM_PUBLIC; i++) {
    IPAddress ip;
    if (resolve(PUBLIC_SERVERS[i], ip)) {
      if (ntpQuery(PUBLIC_SERVERS[i], ip)) publicOK = true;
    }
    delay(200);
  }

  // 6. HTTP fallback
  Serial.println("\n[5] HTTP Date fallback (TCP 80)");
  httpOK = httpDate();

  // 7. Real stack
  Serial.println("\n[6] Full SNTP stack, Central time");
  stackOK = sntpStack();

  // Verdict
  Serial.println("\n=== Verdict ===");
  if (stackOK) {
    Serial.println("PASS: standard NTP works. Build the clock as planned.");
  } else if (publicOK) {
    Serial.println("PARTIAL: raw NTP reached a public server but the stack didn't sync.");
    Serial.println("         Probably DNS or timing. Rerun; if it repeats, use the server that answered.");
  } else if (localOK) {
    Serial.printf("LOCAL ONLY: public NTP blocked, but %s answers.\n", localNtp.toString().c_str());
    Serial.println("            Point configTzTime at that address.");
  } else if (httpOK) {
    Serial.println("HTTP ONLY: UDP 123 looks blocked. Use the HTTP Date header fallback.");
  } else {
    Serial.println("FAIL: no time source reachable. Run on the DS3231 alone, or talk to IT.");
  }

  // Connect, sync, disconnect
  udp.stop();
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  Serial.println("\nWiFi off. Clock keeps running from the synced system time:");
}

// ------------------------------------------------------------------- loop

void loop() {
  static uint32_t last = 0;
  if (stackOK && millis() - last >= 10000) {
    last = millis();
    struct tm lt;
    if (getLocalTime(&lt, 0)) {
      char buf[40];
      strftime(buf, sizeof buf, "  %I:%M:%S %p %Z", &lt);
      Serial.println(buf);
    }
  }
}
