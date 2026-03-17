#include <Arduino.h>
#include <PubSubClient.h>
#include <ESP8266WiFi.h>
#include <SPI.h>
#include <TFT_eSPI.h>
#include <JPEGDecoder.h>
#include <WiFiUdp.h>
#include <NTPClient.h>
#include <WString.h>
#include <OneButton.h>

// ====================== 配置项（集中管理，方便修改） ======================
// WiFi配置
const char* WIFI_SSID = "iQOO";
const char* WIFI_PWD = "llllffff";
const uint8_t WIFI_CONNECT_TIMEOUT = 10; // WiFi连接超时时间（秒）

// MQTT配置
const char* MQTT_SERVER = "broker.emqx.io";
const uint16_t MQTT_PORT = 1883;
const char* MQTT_TOPIC = "tempsss";

// 屏幕配置
const uint8_t TFT_ROTATION = 0; // 屏幕旋转角度

// ====================== 全局变量（分类整理+注释优化） ======================
// 时间/页面相关变量
int currentSec = 0;          // 当前秒
int currentMinute = 0;       // 当前分
int currentHour = 0;         // 当前时
int weekDay = 0;             // 星期几
int currentWeek = 10;        // 预留周数
int page_num = 0;            // 当前显示页面
int page_num_read = 0;       // 预留页面读取标记

// 传感器数据变量
float temp_read = 0.0;       // DHT22温度
float humi_read = 0.0;       // DHT22湿度
float pres_read = 101.325;   // 气压（kPa，默认标准大气压）
float alti_read = 0.0;       // 海拔
float co2_read = 0.0;        // CO2浓度（SGP30预留）
float tvoc_read = 0.0;       // TVOC/甲烷（SGP30预留）

// 辅助变量
String wind_speed = "";      // 预留风速
unsigned long myTime = 0;    // 预留时间戳
char tempc, humic, presc, altic, pm25; // 预留字符型传感器数据
bool sgp30_available = false;// SGP30传感器是否可用标记

// ====================== 资源引入（位置调整，逻辑更顺） ======================
#include "O128.h"
#include "humi.h"
#include "temp.h"
#include "chars.h"
#include "network.h"

// ====================== 硬件对象（集中声明+注释） ======================
// 网络相关对象
WiFiClient wifiClient;                       // WiFi客户端对象
PubSubClient mqttClient(wifiClient);         // MQTT客户端对象
WiFiUDP ntpUDP;                              // NTP网络UDP对象
NTPClient timeClient(ntpUDP, "ntp.aliyun.com", 60 * 60 * 8, 30 * 60 * 1000); // NTP时间客户端

// 屏幕相关对象
TFT_eSPI tft = TFT_eSPI();                   // TFT屏幕对象
TFT_eSprite clk = TFT_eSprite(&tft);         // TFT画布对象

// 按键对象
OneButton btn = OneButton(D2, true, true);   // D2引脚按键对象（开启内部上拉，单击触发）

// ====================== 函数声明（分类整理+语义化命名） ======================
// 按键处理
static void singleClick();

// 页面显示
void showPage1();            // 温湿度页面（原newpage1）
void showPage2();            // 气压/海拔/CO2/TVOC页面（原newpage2）
void showPage3();            // 测试页面（原page3）
void showDisconnectPage();   // 断网提示页面（原page_not_connect）

// 网络相关
void connectWifi(const char *wifiName, const char *wifiPassword, uint8_t waitTime); // WiFi连接
uint8_t connectMQTT();                                                             // MQTT连接
void handleMQTTData(char *topic, byte *payload, unsigned int length);              // MQTT数据解析（原getMQTT）

// 辅助显示
void displayTime();          // 显示时间（原display_time）
void setWeekday(String weekday, int num);     // 设置星期显示（原setweekday）
void drawArrayJpeg(const uint8_t arrayname[], uint32_t array_size, int xpos, int ypos); // 绘制JPEG图片
void renderJPEG(int xpos, int ypos);          // JPEG渲染核心函数

// 传感器预留
void initSGP30();            // SGP30初始化
void readSGP30Data();        // SGP30数据读取

// 工具宏
#define minimum(a, b) (((a) < (b)) ? (a) : (b))

// ====================== 初始化函数（setup） ======================
void setup()
{
  // 1. 串口初始化
  Serial.begin(115200);
  
  // 2. 屏幕初始化
  tft.begin();
  Serial.println("\n🔧 终端初始化中，请稍候...");
  tft.setRotation(TFT_ROTATION);
  tft.fillScreen(TFT_WHITE);
  
  // 3. 显示开机图片
  drawArrayJpeg(O128, sizeof(O128), 0, 16);
  
  // 4. 网络初始化
  connectWifi(WIFI_SSID, WIFI_PWD, WIFI_CONNECT_TIMEOUT); // 连接WiFi
  connectMQTT();                                          // 连接MQTT

  // 5. 硬件信息打印
  Serial.printf("📱 终端MAC地址: %s\n", WiFi.macAddress().c_str());

  // 6. 按键初始化
  btn.attachClick(singleClick);

  // 7. 传感器初始化（预留）
  initSGP30();

  // 8. 设置初始页面
  page_num = 1;
  Serial.println("✅ 终端初始化完成，等待接收本体数据");
}

// ====================== 主循环函数（loop） ======================
void loop()
{
  // WiFi断开重连逻辑
  if (WiFi.status() != WL_CONNECTED)
  {
    Serial.println("⚠️ WiFi断开，重新连接...");
    connectWifi(WIFI_SSID, WIFI_PWD, WIFI_CONNECT_TIMEOUT);
    showDisconnectPage(); // 显示断网页面
    connectMQTT();        // 重连MQTT
  }
  else
  {
    // MQTT心跳保活
    if (mqttClient.connected())
    {
      mqttClient.loop();
    }
    else
    {
      connectMQTT(); // MQTT断开重连
    }

    // 按键扫描
    btn.tick();

    // SGP30数据读取（预留）
    if (sgp30_available)
    {
      static unsigned long last_sgp30_read = 0;
      if (millis() - last_sgp30_read > 1000)
      {
        readSGP30Data();
        last_sgp30_read = millis();
      }
    }

    // 页面刷新
    delay(100);
    if (page_num == 1)
    {
      showPage1();
    }
    if (page_num == 2)
    {
      showPage2();
    }
  }
}

// ====================== 页面显示函数 ======================
// 页面1：温湿度显示（无镜像，坐标适配）
void showPage1()
{
  clk.setColorDepth(16);
  clk.createSprite(128, 160); // 原始尺寸，不互换
  clk.fillSprite(TFT_WHITE);
  clk.setRotation(TFT_ROTATION); // 使用配置项，统一管理

  // 显示时间
  displayTime();

  // 加载字体
  clk.loadFont(msyh16);

  // 温度图标+数值（修正镜像后的坐标）
  clk.pushImage(10, 45, TEMPFIN_WIDTH, TEMPFIN_HEIGHT, tempfin);
  clk.setCursor(64, 55);
  clk.setTextColor(TFT_BLACK);
  clk.setTextSize(1);
  clk.printf("%.2f°C", temp_read);

  // 湿度图标+数值（修正镜像后的坐标）
  clk.pushImage(10, 95, HUMIFIN_WIDTH, HUMIFIN_HEIGHT, humifin);
  clk.setCursor(64, 105);
  clk.setTextColor(TFT_BLACK);
  clk.setTextSize(1);
  clk.printf("%.2f%%", humi_read);

  // 边框
  clk.drawRect(0, 0, 128, 160, tft.alphaBlend(128, TFT_RED, TFT_WHITE));
  clk.drawFastHLine(0, 29, 128, tft.alphaBlend(128, TFT_RED, TFT_WHITE));

  // 推送显示
  page_num = 1;
  clk.pushSprite(0, 0);
  clk.deleteSprite();
  clk.unloadFont();
}

// 页面2：气压/海拔/CO2/甲烷（无镜像，坐标适配）
void showPage2()
{
  clk.setColorDepth(16);
  clk.createSprite(128, 160); // 原始尺寸，不互换
  clk.fillSprite(TFT_WHITE);
  clk.setRotation(TFT_ROTATION); // 使用配置项，统一管理

  // 显示时间
  displayTime();

  // 边框/分隔线
  clk.drawRect(0, 0, 128, 160, tft.alphaBlend(128, TFT_RED, TFT_WHITE));
  clk.drawFastHLine(0, 29, 128, tft.alphaBlend(128, TFT_RED, TFT_WHITE));
  clk.drawFastHLine(0, 95, 128, tft.alphaBlend(128, TFT_RED, TFT_WHITE));
  clk.drawFastVLine(64, 30, 128, tft.alphaBlend(128, TFT_RED, TFT_WHITE));

  // 加载字体
  clk.loadFont(msyh16);
  clk.setTextColor(TFT_BLACK);

  // 1. 气压显示
  clk.setCursor(14, 35);
  clk.println("气压");
  clk.setCursor(16, 50);
  clk.println("kPa");
  clk.setCursor(2, 66);
  clk.printf("%.3f", pres_read);

  // 2. 海拔显示
  clk.setCursor(14 + 64 + 2, 35);
  clk.println("海拔");
  clk.setCursor(16 + 64 + 8, 50);
  clk.println("m");
  clk.setCursor(2 + 64 + 10, 66);
  clk.printf("%.2f", alti_read);

  // 3. CO2显示
  clk.setCursor(16, 35 + 65);
  clk.println("CO2");
  clk.setCursor(16, 50 + 65);
  clk.println("ppm");
  clk.setCursor(10, 66 + 65 + 2);
  clk.printf("%.0f", co2_read);

  // 4. 甲烷（TVOC）显示
  clk.setCursor(14 + 64 + 2, 35 + 65);
  clk.println("甲烷");
  clk.setCursor(16 + 64, 50 + 65);
  clk.println("ppb");
  clk.setCursor(2 + 64 + 10 + 2, 66 + 65 + 2);
  clk.printf("%.0f", tvoc_read);

  // 推送显示
  page_num = 2;
  clk.pushSprite(0, 0);
  clk.deleteSprite();
  clk.unloadFont();
}

// ====================== 网络相关函数 ======================
// WiFi连接函数
void connectWifi(const char *wifiName, const char *wifiPassword, uint8_t waitTime)
{
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  WiFi.begin(wifiName, wifiPassword);
  uint8_t count = 0;
  Serial.printf("📶 连接WiFi: %s\n", wifiName);

  while (WiFi.status() != WL_CONNECTED)
  {
    delay(1000);
    Serial.printf("  等待连接...%ds\n", ++count);
    if (count >= waitTime)
    {
      Serial.println("❌ WiFi连接超时");
      return;
    }
  }
  Serial.printf("✅ WiFi连接成功 | IP: %s\n", WiFi.localIP().toString().c_str());
}

// MQTT数据解析（替换TextParser，用strtok解决）
void handleMQTTData(char *topic, byte *payload, unsigned int length)
{
  Serial.printf("\n📥 收到MQTT数据（主题：%s）: ", topic);

  // 转换payload为C字符串
  char payload_buf[128];
  unsigned int i;
  for (i = 0; i < length && i < sizeof(payload_buf) - 1; i++)
  {
    payload_buf[i] = (char)payload[i];
    Serial.print(payload_buf[i]);
  }
  payload_buf[i] = '\0';
  Serial.println();

  // 按逗号分割
  char *token = strtok(payload_buf, ",");
  int fieldIndex = 0;

  while (token != NULL && fieldIndex < 6)
  {
    Serial.printf("  字段%d: %s\n", fieldIndex, token);
    float value = atof(token);

    switch (fieldIndex)
    {
    case 0:
      temp_read = value;
      break; // 温度
    case 1:
      humi_read = value;
      break; // 湿度
    case 2:
      pres_read = value / 1000.0;
      break; // 气压（hPa→kPa）
    case 3:
      alti_read = value;
      break; // 海拔
    case 4:
      co2_read = value;
      break; // CO2
    case 5:
      tvoc_read = value;
      break; // TVOC
    default:
      break;
    }

    token = strtok(NULL, ",");
    fieldIndex++;
  }

  // 打印解析结果
  Serial.printf("🔍 解析完成：温度=%.2f°C | 湿度=%.2f%% | 气压=%.3fkPa | 海拔=%.2fm | CO2=%.0fppm | TVOC=%.0fppb\n",
                temp_read, humi_read, pres_read, alti_read, co2_read, tvoc_read);
}

// MQTT连接函数
uint8_t connectMQTT()
{
  if (WiFi.status() != WL_CONNECTED)
  {
    Serial.println("❌ WiFi未连接，跳过MQTT连接");
    return -1;
  }

  mqttClient.setServer(MQTT_SERVER, MQTT_PORT);
  mqttClient.setCallback(handleMQTTData);

  // 客户端ID
  String clientId = "TFT_Terminal_" + WiFi.macAddress();
  if (!mqttClient.connect(clientId.c_str()))
  {
    Serial.printf("❌ MQTT连接失败 | 错误码: %d\n", mqttClient.state());
    return -1;
  }

  // 订阅主题
  mqttClient.subscribe(MQTT_TOPIC);
  Serial.printf("✅ MQTT连接成功 | 订阅主题: %s\n", MQTT_TOPIC);
  return 0;
}

// ====================== 辅助显示函数 ======================
// JPEG绘制（无修改）
void drawArrayJpeg(const uint8_t arrayname[], uint32_t array_size, int xpos, int ypos)
{
  int x = xpos;
  int y = ypos;
  JpegDec.decodeArray(arrayname, array_size);
  renderJPEG(x, y);
  Serial.println("#########################");
}

void renderJPEG(int xpos, int ypos)
{
  uint16_t *pImg;
  uint16_t mcu_w = JpegDec.MCUWidth;
  uint16_t mcu_h = JpegDec.MCUHeight;
  uint32_t max_x = JpegDec.width;
  uint32_t max_y = JpegDec.height;
  uint32_t min_w = minimum(mcu_w, max_x % mcu_w);
  uint32_t min_h = minimum(mcu_h, max_y % mcu_h);
  uint32_t win_w = mcu_w;
  uint32_t win_h = mcu_h;
  uint32_t drawTime = millis();
  max_x += xpos;
  max_y += ypos;

  while (JpegDec.readSwappedBytes())
  {
    pImg = JpegDec.pImage;
    int mcu_x = JpegDec.MCUx * mcu_w + xpos;
    int mcu_y = JpegDec.MCUy * mcu_h + ypos;

    if (mcu_x + mcu_w <= max_x)
      win_w = mcu_w;
    else
      win_w = min_w;
    if (mcu_y + mcu_h <= max_y)
      win_h = mcu_h;
    else
      win_h = min_h;

    if (win_w != mcu_w)
    {
      uint16_t *cImg = pImg + win_w;
      int p = 0;
      for (int h = 1; h < win_h; h++)
      {
        p += mcu_w;
        for (int w = 0; w < win_w; w++)
        {
          *cImg = *(pImg + w + p);
          cImg++;
        }
      }
    }

    if ((mcu_x + win_w) <= tft.width() && (mcu_y + win_h) <= tft.height())
    {
      tft.pushRect(mcu_x, mcu_y, win_w, win_h, pImg);
    }
    else if ((mcu_y + win_h) >= tft.height())
      JpegDec.abort();
  }

  drawTime = millis() - drawTime;
  Serial.print(F("🖼️ JPEG渲染时间: "));
  Serial.print(drawTime);
  Serial.println(F(" ms"));
}

// 星期显示（无镜像）
void setWeekday(String weekday, int num)
{
  clk.setCursor(104, 12, 1);
  clk.setTextColor(TFT_DARKGREEN);
  clk.setTextSize(1);
  clk.println(weekday);
}

// 断网页面（无镜像，坐标适配）
void showDisconnectPage()
{
  clk.setColorDepth(16);
  clk.createSprite(128, 160);
  clk.fillSprite(TFT_WHITE);
  clk.setRotation(TFT_ROTATION); // 使用配置项，统一管理

  // 断网图标+文字
  clk.pushImage(13, 13, NETWORK_WIDTH, NETWORK_HEIGHT, network);
  clk.setCursor(13, 80);
  clk.setTextColor(TFT_BLACK);
  clk.loadFont(msyh16);
  clk.println("未连接到网络");

  clk.pushSprite(0, 0);
  clk.deleteSprite();
  clk.unloadFont();
}

// 时间显示（无镜像）
void displayTime()
{
  timeClient.update();
  currentSec = timeClient.getSeconds();
  currentMinute = timeClient.getMinutes();
  currentHour = timeClient.getHours();
  weekDay = timeClient.getDay();

  // 时间显示
  clk.setTextDatum(CC_DATUM);
  clk.setTextColor(TFT_BLACK);
  clk.setTextSize(2);
  clk.setCursor(4, 8, 1);
  Serial.println(timeClient.getFormattedTime());
  clk.println(timeClient.getFormattedTime());

  // 星期显示
  switch (weekDay)
  {
  case 0:
    setWeekday("SUN", weekDay);
    break;
  case 1:
    setWeekday("MON", weekDay);
    break;
  case 2:
    setWeekday("TUE", weekDay);
    break;
  case 3:
    setWeekday("WED", weekDay);
    break;
  case 4:
    setWeekday("THU", weekDay);
    break;
  case 5:
    setWeekday("FRI", weekDay);
    break;
  case 6:
    setWeekday("SAT", weekDay);
    break;
  default:
    break;
  }
}

// ====================== 按键处理函数 ======================
// 按键切换页面
static void singleClick()
{
  Serial.println("🔘 按键单击，切换页面");
  page_num = (page_num == 1) ? 2 : 1;
}

// ====================== 传感器预留函数 ======================
// SGP30预留初始化（空实现）
void initSGP30()
{
  sgp30_available = false;
  Serial.println("ℹ️ SGP30传感器未接入，使用MQTT数据或默认值");
}

// SGP30数据读取（空实现）
void readSGP30Data()
{
  // 后续接入SGP30时添加代码
}