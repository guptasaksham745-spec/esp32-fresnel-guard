#include <ESP8266WiFi.h>
#include <WiFiUdp.h>

const char* ssid = "FresnelTX";
const char* pass = "12345678";

WiFiUDP udp;
IPAddress broadcastIP(192, 168, 4, 255);
const unsigned int udpPort = 4210;

void setup() {
  Serial.begin(115200);
  WiFi.mode(WIFI_AP);
  WiFi.softAP(ssid, pass);

  Serial.println();
  Serial.println("FresnelTX Access Point started!");
  Serial.print("AP IP address: ");
  Serial.println(WiFi.softAPIP());
}

void loop() {
  // Send a tiny UDP packet every 15ms (~66 packets/sec)
  udp.beginPacket(broadcastIP, udpPort);
  udp.write("P");
  udp.endPacket();
  delay(15);
}