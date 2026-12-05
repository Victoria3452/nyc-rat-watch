
/**************************************************************************
NYC RAT WATCH
Fetch NYC 311 rat sighting information and display it on the screen.

RIGHT BUTTON (GPIO 35): Switch screens
LEFT BUTTON  (GPIO 0):  Change options on the current screen
**************************************************************************/

#include "TFT_eSPI.h"
#include <WiFi.h>
#include <HTTPClient.h>
#include <Arduino_JSON.h>
#include <time.h>
#include <LittleFS.h>
#include <ESP32Servo.h>

// Replace these with your Wi-Fi credentials.
const char* ssid = "YOUR_WIFI";
const char* password = "YOUR_WIFI_PASSWORD";

#define SERVO_PIN 27

#define SERVO_MIN_US 500
#define SERVO_MAX_US 2400

const int SERVO_LEFT = 68;
const int SERVO_CENTER = 88;
const int SERVO_RIGHT = 108;

Servo pointerServo;

int currentServoAngle = -1;

#define BUTTON_LEFT 0
#define BUTTON_RIGHT 35

volatile bool leftButtonPressed = false;
volatile bool rightButtonPressed = false;

TFT_eSPI tft = TFT_eSPI();

int screenIndex = 0;

// Store the 5 nearby sightings.
JSONVar sightings;
int currentSighting = 0;
int sightingCount = 0;

int timeframeIndex = 0;

const char* timeframeLabels[] = {
  "LAST 24 HOURS",
  "LAST 7 DAYS",
  "LAST 30 DAYS"
};

const long timeframeSeconds[] = {
  24L * 60 * 60,
  7L * 24 * 60 * 60,
  30L * 24 * 60 * 60
};

long totalSightings = -1;

// Cached totals: 0 = 24 hours, 1 = 7 days, 2 = 30 days.
long cachedTotals[3] = {-1, -1, -1};

// Retry unavailable data every 60 seconds.
unsigned long lastDataRetryMillis = 0;
const unsigned long DATA_RETRY_INTERVAL_MS = 60000;

// Citywide activity: -1 = unavailable, 0 = LOW, 1 = MEDIUM, 2 = HIGH
const int ACTIVITY_HISTORY_WEEKS = 12;
int citywideActivityLevel = -1;

// Retry citywide activity if its calculation fails.
unsigned long lastActivityRetryMillis = 0;
const unsigned long ACTIVITY_RETRY_INTERVAL_MS = 60000;

long activityLowThreshold = -1;
long activityHighThreshold = -1;

JSONVar boroughData;
int boroughCount = 0;
bool boroughDataLoaded = false;
int selectedBorough = 0;

bool nearbySightingsLoaded = false;
int selectedSighting = 0;


// --------------------------------------------------
// TYPOGRAPHY
// --------------------------------------------------

// Inter is used selectively for titles and addresses.
// Built-in TFT fonts handle most smaller text.

bool littleFSReady = false;

const char* INTER_BOLD_FONT = "Inter-Bold11";
const char* INTER_MEDIUM_FONT = "Inter-Bold11";


void drawInterCentered(const String& text, int x, int y,
                       const char* fontName, uint16_t color) {

  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(color, TFT_BLACK);

  if (littleFSReady) {
    tft.loadFont(fontName, LittleFS);
    tft.drawString(text, x, y);
    tft.unloadFont();

  } else {
    // Built-in font fallback if LittleFS is unavailable.
    tft.drawCentreString(text, x, y, 2);
  }
}


void drawScreenTitle(const char* title) {

  // Move title down slightly to prevent clipping.
  drawInterCentered(
    String(title),
    120,
    13,
    INTER_BOLD_FONT,
    TFT_WHITE
  );
}


// --------------------------------------------------
// SETUP
// --------------------------------------------------

void setup() {

  Serial.begin(115200);

  tft.init();
  tft.setRotation(1);
  tft.fillScreen(TFT_BLACK);

  ESP32PWM::allocateTimer(0);

  pointerServo.setPeriodHertz(50);
  pointerServo.attach(
    SERVO_PIN,
    SERVO_MIN_US,
    SERVO_MAX_US
  );

  movePointer(SERVO_CENTER);

  // Mount LittleFS for custom Inter fonts.
  if (!LittleFS.begin(false)) {

    Serial.println("LittleFS mount failed! Using built-in fonts.");
    littleFSReady = false;

  } else {

    Serial.println("LittleFS mounted successfully!");
    littleFSReady = true;
  }

  drawScreenTitle("NYC Rat Watch");

  Serial.print("Display dimensions: ");
  Serial.print(tft.width());
  Serial.print(" x ");
  Serial.println(tft.height());


  // Connect to Wi-Fi.
  WiFi.begin(ssid, password);
  WiFi.setAutoReconnect(true);

  while (WiFi.status() != WL_CONNECTED) {
    delay(1000);
    Serial.println("Connecting to WiFi...");
  }

  Serial.print("Connected to WiFi network with IP Address: ");
  Serial.println(WiFi.localIP());


  // Set New York timezone, including daylight saving time.
  setenv("TZ", "EST5EDT,M3.2.0/2,M11.1.0/2", 1);
  tzset();

  configTime(0, 0, "pool.ntp.org", "time.nist.gov");

  while (time(nullptr) < 100000) {
    delay(500);
    Serial.print(".");
  }

  Serial.println("Time synchronized!");


  // Fetch and cache all three NYC totals.
  if (WiFi.status() == WL_CONNECTED) {
    fetchAllSightingsCounts();
  } else {
    Serial.println("WiFi not connected");
  }


  // Set up buttons.
  pinMode(BUTTON_LEFT, INPUT_PULLUP);
  pinMode(BUTTON_RIGHT, INPUT_PULLUP);

  attachInterrupt(
    digitalPinToInterrupt(BUTTON_LEFT),
    pressedLeftButton,
    FALLING
  );

  attachInterrupt(
    digitalPinToInterrupt(BUTTON_RIGHT),
    pressedRightButton,
    FALLING
  );

}


// --------------------------------------------------
// LEGACY SIGHTING FETCH
// --------------------------------------------------

void fetchSightings() {

  HTTPClient http;

  String url =
    "https://data.cityofnewyork.us/resource/erm2-nwe9.json";

  url += "?$select=created_date,borough,incident_address";
  url += "&$where=complaint_type%3D%27Rodent%27%20AND%20descriptor%3D%27Rat%20Sighting%27%20AND%20created_date%20%3E%3D%20%272026-11-18T00%3A00%3A00%27";
  url += "&$order=created_date%20DESC";
  url += "&$limit=5";

  Serial.println(url);

  http.begin(url);

  int httpResponseCode = http.GET();

  if (httpResponseCode > 0) {

    String response = http.getString();
    Serial.println(response);

    sightings = JSON.parse(response);

    if (JSON.typeof(sightings) == "undefined") {
      Serial.println("Parsing input failed!");
      http.end();
      return;
    }

    sightingCount = sightings.length();

    Serial.print("Number of sightings: ");
    Serial.println(sightingCount);

    currentSighting = 0;
    displaySighting();

  } else {

    Serial.print("HTTP request failed: ");
    Serial.println(httpResponseCode);
  }

  http.end();
}

void movePointer(int angle) {

  angle = constrain(angle, SERVO_LEFT, SERVO_RIGHT);

  if (angle == currentServoAngle) {
    return;
  }

  pointerServo.write(angle);
  currentServoAngle = angle;
}

// Convert the screen's horizontal pointer position into a servo angle.
// Left side of display = left servo position.
// Right side of display = right servo position.
int pointerXToServoAngle(int pointerX) {

  pointerX = constrain(pointerX, 12, 228);

  return map(
    pointerX,
    12, 228,
    SERVO_RIGHT, SERVO_LEFT
  );
}

// --------------------------------------------------
// LOADING AND ERROR SCREENS
// --------------------------------------------------

void displayLoadingScreen(const char* message) {

  tft.fillScreen(TFT_BLACK);
  tft.setTextDatum(MC_DATUM);

  drawScreenTitle(message);

  tft.setTextColor(TFT_GREEN, TFT_BLACK);
  tft.drawCentreString("LOADING...", 120, 76, 2);
}


void displayErrorScreen(const char* message) {

  tft.fillScreen(TFT_BLACK);
  tft.setTextDatum(MC_DATUM);

  drawScreenTitle("ERROR");

  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.drawCentreString(message, 120, 60, 2);

  tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  tft.drawCentreString("PRESS A BUTTON", 120, 95, 1);
}


// --------------------------------------------------
// SCREEN 1: NYC OVERVIEW
// --------------------------------------------------

void updateOverviewPointer() {

  if (citywideActivityLevel == 0) {
    movePointer(SERVO_RIGHT);      // LOW
  }
  else if (citywideActivityLevel == 1) {
    movePointer(SERVO_CENTER);    // MEDIUM
  }
  else if (citywideActivityLevel == 2) {
    movePointer(SERVO_LEFT);     // HIGH
  }
  else {
    movePointer(SERVO_CENTER);    // Activity unavailable
  }
}

// Draw the citywide reported activity indicator.
void drawCitywideActivityIndicator() {

  tft.setTextDatum(MC_DATUM);

  uint16_t activeColor = TFT_LIGHTGREY;
  String activityLabel = "CITYWIDE ACTIVITY: N/A";

  if (citywideActivityLevel == 0) {
    activeColor = TFT_GREEN;
    activityLabel = "CITYWIDE ACTIVITY: LOW";
  }
  else if (citywideActivityLevel == 1) {
    activeColor = TFT_YELLOW;
    activityLabel = "CITYWIDE ACTIVITY: MED";
  }
  else if (citywideActivityLevel == 2) {
    activeColor = TFT_RED;
    activityLabel = "CITYWIDE ACTIVITY: HIGH";
  }

  // Activity label.
  tft.setTextColor(activeColor, TFT_BLACK);
  tft.drawCentreString(activityLabel, 120, 100, 1);

  // Draw three inactive segments.
  int segmentWidth = 68;
  int segmentGap = 6;
  int segmentY = 111;

  for (int i = 0; i < 3; i++) {

    int segmentX = 12 + i * (segmentWidth + segmentGap);

    tft.fillRect(
      segmentX,
      segmentY,
      segmentWidth,
      4,
      TFT_DARKGREY
    );
  }

  // Highlight the active segment and position its pointer.
  if (citywideActivityLevel >= 0) {

    int pointerX =
      46 + citywideActivityLevel * (segmentWidth + segmentGap);

    int activeSegmentX =
      12 + citywideActivityLevel * (segmentWidth + segmentGap);

    tft.fillRect(
      activeSegmentX,
      segmentY,
      segmentWidth,
      4,
      activeColor
    );

    tft.fillTriangle(
      pointerX - 4, 105,
      pointerX + 4, 105,
      pointerX, 110,
      activeColor
    );
  }

  // Scale labels.
  tft.setTextColor(
    citywideActivityLevel == 0 ? TFT_GREEN : TFT_LIGHTGREY,
    TFT_BLACK
  );
  tft.drawCentreString("LOW", 46, 120, 1);

  tft.setTextColor(
    citywideActivityLevel == 1 ? TFT_YELLOW : TFT_LIGHTGREY,
    TFT_BLACK
  );
  tft.drawCentreString("MED", 120, 120, 1);

  tft.setTextColor(
    citywideActivityLevel == 2 ? TFT_RED : TFT_LIGHTGREY,
    TFT_BLACK
  );
  tft.drawCentreString("HIGH", 194, 120, 1);
}

void displayScreen() {

  tft.fillScreen(TFT_BLACK);
  tft.setTextDatum(MC_DATUM);

  // Inter Bold title.
  drawScreenTitle("NYC Rat Watch");

  // Small built-in font label.
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.drawCentreString("TOTAL SIGHTINGS", 120, 34, 1);

  // Large green built-in numerals.
  tft.setTextColor(TFT_GREEN, TFT_BLACK);

  if (totalSightings >= 0) {
    tft.drawCentreString(String(totalSightings), 120, 49, 4);
  } else {
    tft.drawCentreString("N/A", 120, 49, 4);
  }

  tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  tft.drawCentreString("RAT SIGHTINGS", 120, 72, 1);

  // Selected timeframe.
  tft.setTextColor(TFT_GREEN, TFT_BLACK);
  tft.drawCentreString(
    timeframeLabels[timeframeIndex],
    120,
    85,
    2
  );

  drawCitywideActivityIndicator();
  updateOverviewPointer();

  // // Bottom scale labels.
  // tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);

  // tft.drawCentreString("LOW", 40, 123, 1);
  // tft.drawCentreString("MED", 120, 123, 1);
  // tft.drawCentreString("HIGH", 200, 123, 1);
}




// --------------------------------------------------
// LEGACY SIGHTING DISPLAY
// --------------------------------------------------

void displaySighting() {

  tft.fillScreen(TFT_BLACK);
  tft.setTextDatum(MC_DATUM);

  drawScreenTitle("LATEST SIGHTING");

  if (sightingCount == 0) {

    tft.setTextColor(TFT_GREEN, TFT_BLACK);
    tft.drawCentreString("NO RECENT SIGHTINGS", 120, 65, 1);

    return;
  }

  JSONVar sighting = sightings[currentSighting];

  String date = (const char*)sighting["created_date"];
  String borough = (const char*)sighting["borough"];
  String address = (const char*)sighting["incident_address"];

  String counter = "SIGHTING ";
  counter += String(currentSighting + 1);
  counter += " / ";
  counter += String(sightingCount);

  tft.setTextColor(TFT_GREEN, TFT_BLACK);
  tft.drawCentreString(counter, 120, 39, 2);

  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.drawCentreString(date.substring(0, 16), 120, 65, 1);

  tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  tft.drawCentreString(borough, 120, 86, 1);

  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.drawCentreString(address, 120, 108, 1);

  Serial.println("Displaying sighting:");
  Serial.println(date);
  Serial.println(borough);
  Serial.println(address);
}


// --------------------------------------------------
// SCREEN 2: BOROUGH COMPARISON
// --------------------------------------------------

void displayBoroughScreen() {

  tft.fillScreen(TFT_BLACK);
  tft.setTextDatum(MC_DATUM);

  drawScreenTitle("Borough Comparison");

  tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  tft.drawCentreString("LAST 7 DAYS", 120, 27, 1);


  if (boroughCount == 0) {

    movePointer(SERVO_CENTER);

    tft.setTextColor(TFT_GREEN, TFT_BLACK);
    tft.drawCentreString("NO DATA", 120, 68, 2);

    // Keep bottom scale visible when no data is available.
    tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    tft.drawCentreString("LOW", 40, 123, 1);
    tft.drawCentreString("HIGH", 200, 123, 1);

    return;
  }


  // Find lowest and highest borough counts.
  long lowestCount = String(
    (const char*)boroughData[0]["total"]
  ).toInt();

  long highestCount = String(
    (const char*)boroughData[boroughCount - 1]["total"]
  ).toInt();


  // Display borough names and counts.
  for (int i = 0; i < boroughCount && i < 5; i++) {

    String borough = (const char*)boroughData[i]["borough"];
    String total = (const char*)boroughData[i]["total"];

    int y = 39 + i * 13;

    uint16_t rowColor =
      (i == selectedBorough) ? TFT_GREEN : TFT_WHITE;

    tft.setTextColor(rowColor, TFT_BLACK);
    tft.setTextDatum(TL_DATUM);
    tft.drawString(borough, 9, y, 1);

    tft.setTextColor(TFT_GREEN, TFT_BLACK);
    tft.setTextDatum(TR_DATUM);
    tft.drawString(total, 231, y, 1);
  }


  // Calculate selected borough's position on the scale.
  long selectedCount = String(
    (const char*)boroughData[selectedBorough]["total"]
  ).toInt();

  int pointerX = 120;

  if (highestCount > lowestCount) {

    float position =
      (float)(selectedCount - lowestCount) /
      (float)(highestCount - lowestCount);

    position = constrain(position, 0.0, 1.0);

    pointerX = 12 + round(position * 216);
  }

  // Move physical pointer to selected borough's position.
  movePointer(pointerXToServoAngle(pointerX));


  // Draw comparison scale.
  int barY = 111;
  int barStart = 12;
  int barWidth = 216;

  tft.fillRect(
    barStart,
    barY,
    barWidth,
    5,
    TFT_DARKGREY
  );

  // Selected borough pointer.
  tft.fillTriangle(
    pointerX - 5, 103,
    pointerX + 5, 103,
    pointerX, 109,
    TFT_GREEN
  );


  // Lowest and highest labels.
  tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  tft.setTextDatum(TL_DATUM);

  tft.drawString(
    "LOW " + String(lowestCount),
    12,
    120,
    1
  );

  tft.setTextDatum(TR_DATUM);

  tft.drawString(
    "HIGH " + String(highestCount),
    228,
    120,
    1
  );


  // Debug information.
  Serial.print("Lowest borough count: ");
  Serial.println(lowestCount);

  Serial.print("Highest borough count: ");
  Serial.println(highestCount);

  Serial.print("Selected borough count: ");
  Serial.println(selectedCount);

  Serial.print("Pointer X: ");
  Serial.println(pointerX);
}


// --------------------------------------------------
// SIGHTING AGE CALCULATION
// --------------------------------------------------

time_t getSightingAgeSeconds(String date) {

  int year, month, day, hour, minute, second;

  // Extract date and time from NYC API.
  if (sscanf(
        date.c_str(),
        "%d-%d-%dT%d:%d:%d",
        &year,
        &month,
        &day,
        &hour,
        &minute,
        &second
      ) != 6) {

    return -1;
  }


  struct tm reportTime = {};

  reportTime.tm_year = year - 1900;
  reportTime.tm_mon = month - 1;
  reportTime.tm_mday = day;
  reportTime.tm_hour = hour;
  reportTime.tm_min = minute;
  reportTime.tm_sec = second;
  reportTime.tm_isdst = -1;


  // Interpret API timestamp as New York local time.
  time_t reportTimestamp = mktime(&reportTime);

  if (reportTimestamp == -1) {
    return -1;
  }


  time_t now = time(nullptr);

  double age = difftime(now, reportTimestamp);

  // Protect against negative ages.
  if (age < 0) {
    age = 0;
  }

  return (time_t)age;
}


// --------------------------------------------------
// SCREEN 3: NEARBY SIGHTINGS
// --------------------------------------------------

void displayNearbySightings() {

  tft.fillScreen(TFT_BLACK);
  tft.setTextDatum(MC_DATUM);

  drawScreenTitle("Latest Sightings");

  tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  tft.drawCentreString(
    "116 ST STATION - 0.3 MI",
    120,
    27,
    1
  );


  if (sightingCount == 0) {
    movePointer(SERVO_CENTER);

    tft.setTextColor(TFT_GREEN, TFT_BLACK);
    tft.drawCentreString(
      "NO RECENT SIGHTINGS",
      120,
      65,
      1
    );

    // Retain bottom timeline information.
    tft.fillRect(12, 111, 216, 5, TFT_DARKGREY);

    tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    tft.setTextDatum(TL_DATUM);
    tft.drawString("OLDER", 12, 120, 1);

    tft.setTextDatum(TR_DATUM);
    tft.drawString("NEWER", 228, 120, 1);

    return;
  }


  // Find age range across all loaded sightings.
  time_t youngestAge = -1;
  time_t oldestAge = -1;

  for (int i = 0; i < sightingCount; i++) {

    JSONVar item = sightings[i];

    String itemDate = (const char*)item["created_date"];

    time_t age = getSightingAgeSeconds(itemDate);

    if (age >= 0) {

      if (youngestAge == -1 || age < youngestAge) {
        youngestAge = age;
      }

      if (oldestAge == -1 || age > oldestAge) {
        oldestAge = age;
      }
    }
  }


  // Get currently selected sighting.
  JSONVar sighting = sightings[selectedSighting];

  String date = (const char*)sighting["created_date"];
  String address = (const char*)sighting["incident_address"];
  String borough = (const char*)sighting["borough"];


  // Date and time are the prominent green data point.
  if (date.length() >= 16) {

    String dateLabel = date.substring(5, 7) + "/";
    dateLabel += date.substring(8, 10) + "/";
    dateLabel += date.substring(0, 4);

    String timeLabel = date.substring(11, 16);

    tft.setTextColor(TFT_GREEN, TFT_BLACK);

    tft.drawCentreString(
      dateLabel + "  " + timeLabel,
      120,
      45,
      2
    );
  }


  if (address.length() == 0) {
    address = "ADDRESS UNAVAILABLE";
  }

  if (address.length() > 28) {
    address = address.substring(0, 28);
  }


  // Use the small built-in TFT font for the address.
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setTextDatum(MC_DATUM);
  tft.drawCentreString(
    address,
    120,
    68,
    1
  );


  tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  tft.drawCentreString(borough, 120, 85, 1);


  // Calculate age of selected sighting.
  time_t ageSeconds = getSightingAgeSeconds(date);

  int pointerX = 120;
  String ageLabel = "AGE UNAVAILABLE";

  if (ageSeconds >= 0) {

    long daysAgo = ageSeconds / (24L * 60 * 60);

    ageLabel = String(daysAgo) + " DAYS AGO";


    // Older reports left; newer reports right.
    if (youngestAge >= 0 && oldestAge > youngestAge) {

      float position =
        (float)(oldestAge - ageSeconds) /
        (float)(oldestAge - youngestAge);

      position = constrain(position, 0.0, 1.0);

      pointerX = 12 + round(position * 216);
    }
  }

  // Move physical pointer to selected sighting's age.
  movePointer(pointerXToServoAngle(pointerX));

  tft.setTextColor(TFT_GREEN, TFT_BLACK);
  tft.drawCentreString(ageLabel, 120, 99, 1);


  // Draw timeline.
  int barY = 111;

  tft.fillRect(
    12,
    barY,
    216,
    5,
    TFT_DARKGREY
  );


  // Selected sighting pointer.
  tft.fillTriangle(
    pointerX - 5, 103,
    pointerX + 5, 103,
    pointerX, 109,
    TFT_GREEN
  );


  // Dynamic timeline labels.
  if (youngestAge >= 0 && oldestAge >= 0) {

    long oldestDays = oldestAge / (24L * 60 * 60);
    long youngestDays = youngestAge / (24L * 60 * 60);
    long middleDays = (oldestDays + youngestDays) / 2;

    tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);

    tft.setTextDatum(TL_DATUM);
    tft.drawString(
      String(oldestDays) + "D",
      12,
      120,
      1
    );

    tft.setTextDatum(MC_DATUM);
    tft.drawCentreString(
      String(middleDays) + "D",
      120,
      120,
      1
    );

    tft.setTextDatum(TR_DATUM);
    tft.drawString(
      String(youngestDays) + "D",
      228,
      120,
      1
    );
  }


  // Debug information.
  Serial.println("Displaying nearby sighting:");
  Serial.println(date);
  Serial.println(address);
  Serial.println(borough);

  Serial.print("Age in seconds: ");
  Serial.println(ageSeconds);

  Serial.print("Pointer X: ");
  Serial.println(pointerX);
}


// --------------------------------------------------
// FETCH NYC SIGHTING COUNTS
// --------------------------------------------------

bool fetchSightingsCount(int requestedTimeframe) {

  HTTPClient http;

  // Get current UTC time.
  time_t now = time(nullptr);

  if (now < 100000) {
    Serial.println("Time not synchronized!");
    return false;
  }


  // Calculate beginning of requested timeframe.
  time_t cutoff = now - timeframeSeconds[requestedTimeframe];

  struct tm cutoffTime;

  gmtime_r(&cutoff, &cutoffTime);

  char dateBuffer[25];

  strftime(
    dateBuffer,
    sizeof(dateBuffer),
    "%Y-%m-%dT%H:%M:%S",
    &cutoffTime
  );


  // Build API request.
  String url =
    "https://data.cityofnewyork.us/resource/erm2-nwe9.json";

  url += "?$select=count(*)%20as%20total";

  url += "&$where=complaint_type%3D%27Rodent%27%20AND%20descriptor%3D%27Rat%20Sighting%27%20AND%20created_date%20%3E%3D%20%27";

  url += dateBuffer;
  url += "%27";


  Serial.println();
  Serial.print("Fetching ");
  Serial.println(timeframeLabels[requestedTimeframe]);
  Serial.println(url);


  http.begin(url);

  int httpResponseCode = http.GET();


  if (httpResponseCode == 200) {

    String response = http.getString();

    Serial.println("RAW API RESPONSE:");
    Serial.println(response);

    JSONVar result = JSON.parse(response);


    if (
      JSON.typeof(result) != "undefined" &&
      result.length() > 0
    ) {

      long count = String(
        (const char*)result[0]["total"]
      ).toInt();


      // Save result in corresponding cache slot.
      cachedTotals[requestedTimeframe] = count;

      Serial.print("Cached ");
      Serial.print(timeframeLabels[requestedTimeframe]);
      Serial.print(": ");
      Serial.println(count);

      http.end();

      return true;

    } else {

      Serial.println("JSON parsing failed!");
    }

  } else {

    Serial.print("HTTP request failed: ");
    Serial.println(httpResponseCode);

    if (httpResponseCode > 0) {
      Serial.println(http.getString());
    }
  }


  http.end();

  return false;
}


bool fetchCountForWindow(time_t startTime, time_t endTime, long &count) {

  HTTPClient http;

  // Convert both window boundaries to UTC strings.
  struct tm startTm;
  struct tm endTm;

  gmtime_r(&startTime, &startTm);
  gmtime_r(&endTime, &endTm);

  char startBuffer[25];
  char endBuffer[25];

  strftime(startBuffer, sizeof(startBuffer),
           "%Y-%m-%dT%H:%M:%S", &startTm);

  strftime(endBuffer, sizeof(endBuffer),
           "%Y-%m-%dT%H:%M:%S", &endTm);

  String url =
    "https://data.cityofnewyork.us/resource/erm2-nwe9.json";

  url += "?$select=count(*)%20as%20total";

  url += "&$where=complaint_type%3D%27Rodent%27";
  url += "%20AND%20descriptor%3D%27Rat%20Sighting%27";

  url += "%20AND%20created_date%20%3E%3D%20%27";
  url += startBuffer;
  url += "%27";

  url += "%20AND%20created_date%20%3C%20%27";
  url += endBuffer;
  url += "%27";

  http.begin(url);
  http.setTimeout(10000);

  int responseCode = http.GET();

  if (responseCode == 200) {

    String response = http.getString();
    JSONVar result = JSON.parse(response);

    if (JSON.typeof(result) != "undefined" &&
        result.length() > 0) {

      count = String(
        (const char*)result[0]["total"]
      ).toInt();

      http.end();
      return true;
    }
  }

  Serial.print("Historical count request failed: ");
  Serial.println(responseCode);

  http.end();
  return false;
}


void fetchCitywideActivity() {

  Serial.println();
  Serial.println("Calculating citywide rat activity...");

  time_t now = time(nullptr);

  if (now < 100000 || cachedTotals[1] < 0) {
    Serial.println("Activity calculation unavailable.");
    citywideActivityLevel = -1;
    return;
  }

  const time_t WEEK_SECONDS = 7L * 24 * 60 * 60;

  long historicalCounts[ACTIVITY_HISTORY_WEEKS];

  // Fetch the 12 seven-day periods immediately before
  // the current rolling seven-day period.
  for (int i = 0; i < ACTIVITY_HISTORY_WEEKS; i++) {

    time_t endTime = now - (WEEK_SECONDS * (i + 1));
    time_t startTime = endTime - WEEK_SECONDS;

    Serial.print("Fetching historical week ");
    Serial.println(i + 1);

    if (!fetchCountForWindow(
          startTime,
          endTime,
          historicalCounts[i])) {

      Serial.println("Could not complete activity calculation.");
      citywideActivityLevel = -1;
      return;
    }

    Serial.print("Historical count: ");
    Serial.println(historicalCounts[i]);

    delay(200);
  }

  // Sort historical counts from lowest to highest.
  long sortedCounts[ACTIVITY_HISTORY_WEEKS];

  for (int i = 0; i < ACTIVITY_HISTORY_WEEKS; i++) {
    sortedCounts[i] = historicalCounts[i];
  }

  for (int i = 1; i < ACTIVITY_HISTORY_WEEKS; i++) {

    long key = sortedCounts[i];
    int j = i - 1;

    while (j >= 0 && sortedCounts[j] > key) {
      sortedCounts[j + 1] = sortedCounts[j];
      j--;
    }

    sortedCounts[j + 1] = key;
  }

  // Use the lower and upper thirds of the historical distribution.
  activityLowThreshold = sortedCounts[4];
  activityHighThreshold = sortedCounts[8];

  // Compare the current rolling seven-day count.
  long currentCount = cachedTotals[1];

  if (currentCount < activityLowThreshold) {
    citywideActivityLevel = 0;
  }
  else if (currentCount < activityHighThreshold) {
    citywideActivityLevel = 1;
  }
  else {
    citywideActivityLevel = 2;
  }

  Serial.println();
  Serial.print("Current 7-day count: ");
  Serial.println(currentCount);

  Serial.print("Low threshold: ");
  Serial.println(activityLowThreshold);

  Serial.print("High threshold: ");
  Serial.println(activityHighThreshold);

  Serial.print("Activity level: ");
  Serial.println(citywideActivityLevel);
}

// --------------------------------------------------
// FETCH ALL THREE TIMEFRAMES
// --------------------------------------------------

void fetchAllSightingsCounts() {
  displayLoadingScreen("LOADING RAT DATA");

  // Fetch each timeframe and store its result.
  for (int i = 0; i < 3; i++) {

    fetchSightingsCount(i);

    if (i < 2) {
      delay(1000);
    }
  }

  // Calculate citywide activity independently of the selected timeframe.
  fetchCitywideActivity();

  // Select the first timeframe after loading.
  totalSightings = cachedTotals[timeframeIndex];

  displayScreen();
}

// --------------------------------------------------
// RETRY CITYWIDE ACTIVITY IF UNAVAILABLE
// --------------------------------------------------

void retryCitywideActivity() {

  // Only retry if the activity meter is still unavailable.
  if (citywideActivityLevel != -1) {
    return;
  }

  // Wait 60 seconds between attempts.
  if (millis() - lastActivityRetryMillis <
      ACTIVITY_RETRY_INTERVAL_MS) {
    return;
  }

  lastActivityRetryMillis = millis();

  Serial.println();
  Serial.println("Retrying citywide activity calculation...");

  // Make sure Wi-Fi is connected.
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("WiFi disconnected. Attempting reconnection...");
    WiFi.reconnect();
    return;
  }

  // The activity calculation requires the rolling 7-day count.
  // Fetch it again if it was unavailable.
  if (cachedTotals[1] < 0) {
    Serial.println("Retrying 7-day sighting count...");
    fetchSightingsCount(1);
  }

  // If the 7-day count is still unavailable, try again later.
  if (cachedTotals[1] < 0) {
    Serial.println("7-day count still unavailable.");
    return;
  }

  // Retry the 12-week historical activity calculation.
  fetchCitywideActivity();

  // If successful, refresh the overview and servo pointer.
  if (citywideActivityLevel >= 0) {

    Serial.println("Citywide activity successfully recovered!");

    if (screenIndex == 0) {
      updateOverviewPointer();
      displayScreen();
    }
  }
}

// --------------------------------------------------
// RETRY UNAVAILABLE SIGHTING COUNTS
// --------------------------------------------------

void retryUnavailableCounts() {

  // Check whether any timeframe is still unavailable.
  bool needsRetry = false;

  for (int i = 0; i < 3; i++) {
    if (cachedTotals[i] < 0) {
      needsRetry = true;
    }
  }

  // Nothing to retry.
  if (!needsRetry) {
    return;
  }

  // Wait 60 seconds between retry attempts.
  if (millis() - lastDataRetryMillis < DATA_RETRY_INTERVAL_MS) {
    return;
  }

  lastDataRetryMillis = millis();

  // Reconnect Wi-Fi if necessary.
  if (WiFi.status() != WL_CONNECTED) {

    Serial.println("WiFi disconnected. Attempting reconnection...");

    WiFi.reconnect();

    return;
  }

  Serial.println();
  Serial.println("Retrying unavailable NYC rat data...");

  // Only request timeframes that previously failed.
  for (int i = 0; i < 3; i++) {

    if (cachedTotals[i] < 0) {

      Serial.print("Retrying: ");
      Serial.println(timeframeLabels[i]);

      fetchSightingsCount(i);

      delay(500);
    }
  }

  // Refresh the displayed value.
  long previousTotal = totalSightings;

  totalSightings = cachedTotals[timeframeIndex];

  // Redraw only if the overview is showing and its value changed.
  if (screenIndex == 0 && totalSightings != previousTotal) {

    Serial.println("Rat data successfully recovered!");

    displayScreen();
  }
}


// --------------------------------------------------
// FETCH BOROUGH COUNTS
// --------------------------------------------------

void fetchBoroughCounts() {

  displayLoadingScreen("Borough Comparison");

  HTTPClient http;

  time_t now = time(nullptr);

  if (now < 100000) {

    Serial.println("Time not synchronized!");

    displayErrorScreen("CLOCK ERROR");

    return;
  }


  time_t cutoff = now - (7L * 24 * 60 * 60);

  struct tm cutoffTime;

  gmtime_r(&cutoff, &cutoffTime);

  char dateBuffer[25];

  strftime(
    dateBuffer,
    sizeof(dateBuffer),
    "%Y-%m-%dT%H:%M:%S",
    &cutoffTime
  );


  String url =
    "https://data.cityofnewyork.us/resource/erm2-nwe9.json";

  url += "?$select=borough,count(*)%20as%20total";

  url += "&$where=complaint_type%3D%27Rodent%27%20AND%20descriptor%3D%27Rat%20Sighting%27%20AND%20created_date%20%3E%3D%20%27";

  url += dateBuffer;

  url += "%27%20AND%20borough%20IS%20NOT%20NULL";

  url += "&$group=borough";
  url += "&$order=total%20ASC";


  Serial.println(url);

  http.begin(url);

  int httpResponseCode = http.GET();


  if (httpResponseCode == 200) {

    String response = http.getString();

    Serial.println(response);

    boroughData = JSON.parse(response);


    if (JSON.typeof(boroughData) == "undefined") {

      Serial.println("Parsing input failed!");

      boroughDataLoaded = false;

      displayErrorScreen("DATA ERROR");

      http.end();

      return;
    }


    boroughCount = boroughData.length();

    Serial.print("Number of boroughs: ");
    Serial.println(boroughCount);

    selectedBorough = 0;

    boroughDataLoaded = true;

    displayBoroughScreen();


  } else {

    Serial.print("HTTP request failed: ");
    Serial.println(httpResponseCode);

    if (httpResponseCode > 0) {
      Serial.println(http.getString());
    }

    boroughDataLoaded = false;

    displayErrorScreen("API REQUEST FAILED");
  }


  http.end();
}


// --------------------------------------------------
// FETCH NEARBY SIGHTINGS
// --------------------------------------------------

void fetchNearbySightings() {

  displayLoadingScreen("Latest Sightings");

  HTTPClient http;

  String url =
    "https://data.cityofnewyork.us/resource/erm2-nwe9.json";

  url += "?$select=created_date,borough,incident_address,latitude,longitude";

  url += "&$where=complaint_type%3D%27Rodent%27";

  url += "%20AND%20descriptor%3D%27Rat%20Sighting%27";

  url += "%20AND%20within_circle%28location%2C40.80806%2C-73.96389%2C482.8%29";

  url += "&$order=created_date%20DESC";

  url += "&$limit=5";


  Serial.println("Fetching nearby rat sightings:");
  Serial.println(url);

  http.begin(url);

  int httpResponseCode = http.GET();


  if (httpResponseCode == 200) {

    String response = http.getString();

    Serial.println("NEARBY SIGHTINGS RESPONSE:");
    Serial.println(response);

    sightings = JSON.parse(response);


    if (JSON.typeof(sightings) != "undefined") {

      sightingCount = sightings.length();

      selectedSighting = 0;

      nearbySightingsLoaded = true;

      Serial.print("Nearby sightings found: ");
      Serial.println(sightingCount);

      displayNearbySightings();


    } else {

      Serial.println("JSON parsing failed!");

      nearbySightingsLoaded = false;

      displayErrorScreen("DATA ERROR");
    }


  } else {

    Serial.print("HTTP request failed: ");
    Serial.println(httpResponseCode);

    nearbySightingsLoaded = false;

    displayErrorScreen("API REQUEST FAILED");
  }


  http.end();
}


// --------------------------------------------------
// BUTTON INTERRUPTS
// --------------------------------------------------

void pressedLeftButton() {
  leftButtonPressed = true;
}

void pressedRightButton() {
  rightButtonPressed = true;
}


void clearButtonFlags() {

  noInterrupts();

  leftButtonPressed = false;
  rightButtonPressed = false;

  interrupts();
}


// --------------------------------------------------
// MAIN LOOP
// --------------------------------------------------

void loop() {
  // Automatically retry any unavailable API data.
  retryUnavailableCounts();
  retryCitywideActivity();
  
  // Read button flags safely.
  bool leftPressed;
  bool rightPressed;

  noInterrupts();

  leftPressed = leftButtonPressed;
  rightPressed = rightButtonPressed;

  leftButtonPressed = false;
  rightButtonPressed = false;

  interrupts();


  // ----------------------------------------------
  // RIGHT BUTTON: SWITCH SCREENS
  // ----------------------------------------------

  if (rightPressed) {

    if (screenIndex == 2) {

      // Nearby sightings: return to NYC overview.
      screenIndex = 0;

      displayScreen();

    } else {

      screenIndex++;


      if (screenIndex == 1) {

        // Open borough comparison.
        selectedBorough = 0;

        if (!boroughDataLoaded) {
          fetchBoroughCounts();
        } else {
          displayBoroughScreen();
        }
      }


      else if (screenIndex == 2) {

        // Open nearby sightings.
        selectedSighting = 0;

        if (!nearbySightingsLoaded) {
          fetchNearbySightings();
        } else {
          displayNearbySightings();
        }
      }
    }


    delay(200);

    clearButtonFlags();

    return;
  }


  // ----------------------------------------------
  // LEFT BUTTON: CHANGE OPTIONS
  // ----------------------------------------------

  if (leftPressed) {

    if (screenIndex == 0) {

      // NYC overview: cycle cached timeframes.
      timeframeIndex = (timeframeIndex + 1) % 3;

      totalSightings = cachedTotals[timeframeIndex];

      displayScreen();
    }


    else if (screenIndex == 1 && boroughCount > 0) {

      // Borough comparison: cycle boroughs.
      selectedBorough =
        (selectedBorough + 1) % boroughCount;

      displayBoroughScreen();
    }


    else if (screenIndex == 2 && sightingCount > 0) {

      // Nearby sightings: cycle through reports.
      selectedSighting =
        (selectedSighting + 1) % sightingCount;

      displayNearbySightings();
    }


    delay(200);

    clearButtonFlags();
  }
}

