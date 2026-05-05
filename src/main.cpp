/*
--- NOTE TO READERS ---
This code is very messy. Realistically the main file should be broken up into smaller source files, however
I am too lazy and not bothered enough by it. Anyways I made it as a gift for my sister's birthday, and as far
as I'm concerned the present is in the thing itself and not the code. Happy birthday to her.
If I forget to put it in the README, the cat pixel art is from https://bowpixel.itch.io/meow-cat-85-animation

Configure the constants below to your needs and preferences.
*/


#include <Arduino.h>
#include <TFT_eSPI.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <kitto.h>

#define ROTARY_S1 19
#define ROTARY_S2 21
#define ROTARY_KEY 22

#define BTN_BLUE 23
#define BTN_RED 4

#define BUZZER 33

#define CHAR_WIDTH 6
#define CHAR_HEIGHT 8

#define SCREENWIDTH 160
#define SCREENHEIGHT 128

#define TIME_X 7
#define TIME_Y 18
#define DATE_X 5
#define DATE_Y 55
#define WEATHER_X 5
#define WEATHER_Y 70

#define NEWALARM_X 5
#define NEWHOUR_Y 40
#define NEWMINUTE_Y 65
#define NEWWEEKENDS_Y 90

#define COLOUR_DARK 0x1084
#define COLOUR_PURPLE1 0xF51F
#define COLOUR_PURPLE2 0xD39B
#define COLOUR_RED 0xd9e9

#ifdef LIGHT_MODE // Never using this lol
#define COLOUR_BACKGROUND COLOUR_PURPLE2
#define COLOUR_PRIMARY COLOUR_DARK
#define COLOUR_SECONDARY COLOUR_DARK
#else
#define COLOUR_BACKGROUND COLOUR_DARK
#define COLOUR_PRIMARY COLOUR_PURPLE1
#define COLOUR_SECONDARY COLOUR_RED
#endif

#define RESYNC_TIME_MS 3600000

const char *ssid = "Wifi name";
const char *password = "wifi pass";

// NOTE : Set time zone here (https://timeapi.io/api/timezone/availabletimezones)
String timeApi = "https://timeapi.io/api/time/current/zone?timeZone=Europe%2FLondon";

// NOTE : Set lat, lon and API key here (https://home.openweathermap.org/api_keys)
const char *weatherApi = "https://api.openweathermap.org/data/2.5/weather?lat={lat}&lon={long}&appid={api key}&units=metric";

int currentS1;
int prevS1 = HIGH;

int roKey;
int prevRoKey = 1;

int btnRed;
int prevBtnRed;

int btnBlue;
int prevBtnBlue;

TFT_eSPI tft = TFT_eSPI();


struct Alarm {
    bool silenced;
    bool weekends;
    int hour, minute;
};

std::vector<Alarm> alarms = {
    Alarm{.weekends = false, .hour = 5, .minute = 30},
    Alarm{.weekends = true, .hour = 20, .minute = 45}
};

Alarm *getActiveAlarm();

struct WeatherInfo {
    String weather;
    int tempMin;
    int tempMax;
    String prevWeather;
    int prevMin;
    int prevMax;
};

WeatherInfo weatherInfo;

struct TimeInfo {
    int prevSeconds;
    int seconds;
    int minute;
    int hour;
    int day;
    int year;
    String dayOfWeek;
    String month;
};

TimeInfo timeInfo;

void updateWeather();
void updateTime();
void resyncTimeWeather(void *params);
void tick(void *params);

void playRingtone();

int prevMillis;

void kitty(void *params);
volatile int prevFrame = 0;
volatile int currentFrame = 0;
static const int frameTime = 100;
volatile int kittoX = 0;
int kittoY = 90;

void setup() {
    // Serial.begin(9600);

    pinMode(ROTARY_S1, INPUT);
    pinMode(ROTARY_S2, INPUT);
    pinMode(ROTARY_KEY, INPUT_PULLUP);

    pinMode(BTN_BLUE, INPUT_PULLUP);
    pinMode(BTN_RED, INPUT_PULLUP);

    tft.init();
    tft.fillScreen(COLOUR_BACKGROUND);
    tft.setRotation(1);
    tft.setTextColor(COLOUR_PRIMARY);
    tft.setTextSize(1);
    tft.setCursor(10, 10);
    tft.print("Hello, world!");

    tft.pushImage(kittoX, kittoY, FRAME_WIDTH, FRAME_HEIGHT, frames[currentFrame], 0x0000);

    WiFi.begin(ssid, password);
    // Serial.printf("Connecting to network %s", ssid);
    while (WiFi.status() != WL_CONNECTED) {
        delay(100);
        // Serial.print(".");
    }
    // Serial.println("");
    // Serial.print("Connected to WiFi network with IP Address: ");
    // Serial.println(WiFi.localIP());

    while (weatherInfo.weather.isEmpty()) {
        updateWeather();
    }
    weatherInfo.prevWeather = weatherInfo.weather;
    weatherInfo.prevMin = weatherInfo.tempMin;
    weatherInfo.prevMax = weatherInfo.tempMax;
    while (timeInfo.month.isEmpty()) {
        updateTime();
    }

    tft.fillScreen(COLOUR_BACKGROUND);

    tft.pushImage(kittoX, kittoY, FRAME_WIDTH, FRAME_HEIGHT, frames[currentFrame], 0x0000);

    tft.setCursor(TIME_X, TIME_Y);
    tft.setTextSize(2);
    tft.setTextColor(COLOUR_PRIMARY);
    tft.printf("%02d : %02d : %02d", timeInfo.hour, timeInfo.minute, timeInfo.seconds);
    
    tft.setCursor(DATE_X, DATE_Y);
    tft.setTextSize(1);
    tft.setTextColor(COLOUR_SECONDARY);
    tft.printf("%s %d %s %d", timeInfo.dayOfWeek, timeInfo.day, timeInfo.month, timeInfo.year);

    tft.setCursor(WEATHER_X, WEATHER_Y);
    tft.setTextSize(1);
    tft.setTextColor(COLOUR_SECONDARY);
    tft.printf("%s, %dC to %dC", weatherInfo.weather, weatherInfo.tempMin, weatherInfo.tempMax);

    prevMillis = millis();
    xTaskCreate(resyncTimeWeather, "resyncTimeWeather", 4096, NULL, 0, NULL);
    xTaskCreate(kitty, "kitty", 4096, NULL, 1, NULL);
    xTaskCreate(tick, "tick", 4096, NULL, 2, NULL);
}

enum ScreenState {
    CLOCK,
    ALARM_LIST,
    ALARM_CREATE,
};

ScreenState screenState = CLOCK;
ScreenState prevScreenState = screenState;

enum CreateAlarmState {
    HOURS,
    MINUTES,
    WEEKENDS
};

CreateAlarmState createAlarmState = HOURS;
CreateAlarmState prevCreateState = HOURS;

Alarm newAlarm = {.hour = 6};

bool scrollLeft, scrollRight, keyDown, blueDown, redDown;

int alarmListSelected;

void loop() {
    currentS1 = digitalRead(ROTARY_S1);
    if (currentS1 != prevS1) {
        prevS1 = currentS1;
        if (currentS1 == LOW && digitalRead(ROTARY_S2) == HIGH){
            scrollLeft = false;
            scrollRight = true;
        } else if (currentS1 == LOW && digitalRead(ROTARY_S2) == LOW) {
            scrollLeft = true;
            scrollRight = false;
        } else {
            scrollLeft = false;
            scrollRight = false;
        }
    }

    prevRoKey = roKey;
    roKey = digitalRead(ROTARY_KEY);
    if (!roKey && prevRoKey) {
        keyDown = true;
    } else {
        keyDown = false;
    }

    prevBtnRed = btnRed;
    btnRed = digitalRead(BTN_RED);
    if (!btnRed && prevBtnRed) {
        redDown = true;
    } else {
        redDown = false;
    }

    prevBtnBlue = btnBlue;
    btnBlue = digitalRead(BTN_BLUE);
    if (!btnBlue && prevBtnBlue) {
        blueDown = true;
    } else {
        blueDown = false;
    }

    if (prevScreenState != screenState) {
        tft.fillScreen(COLOUR_BACKGROUND);
        prevScreenState = screenState;
        switch (screenState) {
        case CLOCK:
            tft.setCursor(TIME_X, TIME_Y);
            tft.setTextColor(COLOUR_PRIMARY);
            tft.setTextSize(2);
            tft.printf("%02d : %02d : %02d", timeInfo.hour, timeInfo.minute, timeInfo.seconds);
            tft.setCursor(DATE_X, DATE_Y);
            tft.setTextColor(COLOUR_SECONDARY);
            tft.setTextSize(1);
            tft.printf("%s %d %s %d", timeInfo.dayOfWeek, timeInfo.day, timeInfo.month, timeInfo.year);
            tft.setCursor(WEATHER_X, WEATHER_Y);
            tft.setTextColor(COLOUR_SECONDARY);
            tft.printf("%s, %dC to %dC", weatherInfo.weather, weatherInfo.tempMax, weatherInfo.tempMin);
            break;
        case ALARM_CREATE:
            tft.setCursor(13, 5);
            tft.setTextSize(2);
            tft.setTextColor(TFT_SKYBLUE);
            tft.print("+NEW ALARM+");
            tft.setCursor(NEWALARM_X, NEWHOUR_Y);
            tft.setTextColor(COLOUR_PRIMARY);
            tft.printf("[HOUR] %02d", newAlarm.hour);
            tft.setCursor(NEWALARM_X, NEWMINUTE_Y);
            tft.setTextColor(COLOUR_SECONDARY);
            tft.printf("MINUTE %02d", newAlarm.minute);
            tft.setCursor(NEWALARM_X, NEWWEEKENDS_Y);
            tft.printf("WEEKENDS %c", newAlarm.weekends ? 'Y' : 'N');
            break;
        case ALARM_LIST:
            tft.setCursor(5, 5);
            tft.setTextSize(1);
            alarmListSelected = 0;
            if (!alarms.empty()) {
                tft.setTextColor(COLOUR_PRIMARY);
                tft.printf("- %02d : %02d %s", alarms[0].hour, alarms[0].minute, alarms[0].weekends ? "" : "(weekdays only)");
                for (int i = 1; i < alarms.size(); i++) {
                    if (i == 12)
                        break;
                    tft.setCursor(5, i * 10 + 5);
                    tft.setTextColor(COLOUR_SECONDARY);
                    tft.printf("%02d : %02d %s", alarms[i].hour, alarms[i].minute, alarms[i].weekends ? "" : "(weekdays only)");
                }
            } else {
                tft.setTextColor(TFT_RED);
                tft.print("No alarms set!");
            }
        }
    }


    Alarm *alarm = getActiveAlarm();
    if (alarm != nullptr) {
        playRingtone();
        if (keyDown) {
            alarm->silenced = true;
            noTone(BUZZER);
        }
    }

    switch (screenState) {
    case CLOCK:
        if (timeInfo.prevSeconds != timeInfo.seconds) {
            timeInfo.prevSeconds = timeInfo.seconds;
            tft.fillRect(0, TIME_Y, SCREENWIDTH, (DATE_Y + CHAR_HEIGHT) - TIME_Y, COLOUR_BACKGROUND);
            tft.setTextSize(2);
            tft.setCursor(TIME_X, TIME_Y);
            tft.setTextColor(COLOUR_PRIMARY);
            tft.printf("%02d : %02d : %02d", timeInfo.hour, timeInfo.minute, timeInfo.seconds);
            tft.setCursor(DATE_X, DATE_Y);
            tft.setTextSize(1);
            tft.setTextColor(COLOUR_SECONDARY);
            tft.printf("%s %d %s %d", timeInfo.dayOfWeek, timeInfo.day, timeInfo.month, timeInfo.year);
        }
        if (weatherInfo.prevMin != weatherInfo.tempMin && weatherInfo.prevMax != weatherInfo.tempMax && weatherInfo.prevWeather != weatherInfo.weather) {
            weatherInfo.prevMin = weatherInfo.tempMin;
            weatherInfo.prevMax = weatherInfo.tempMax;
            weatherInfo.prevWeather = weatherInfo.weather;
            tft.fillRect(0, WEATHER_Y, SCREENWIDTH, SCREENHEIGHT, COLOUR_BACKGROUND);
            tft.setCursor(WEATHER_X, WEATHER_Y);
            tft.setTextSize(1);
            tft.setTextColor(COLOUR_SECONDARY);
            tft.printf("%s, %dC to %dC", weatherInfo.weather, weatherInfo.tempMin, weatherInfo.tempMax);
        }
        if (prevFrame != currentFrame) {
            prevFrame = currentFrame;
            tft.fillRect(0, kittoY, SCREENWIDTH, FRAME_HEIGHT, COLOUR_BACKGROUND);
            tft.pushImage(kittoX, kittoY, FRAME_WIDTH, FRAME_HEIGHT, frames[currentFrame], 0x0000);
        }
        if (blueDown) {
            screenState = ALARM_CREATE;
            delay(200);
        } else if (redDown) {
            screenState = ALARM_LIST;
            delay(200);
        }
        break;
    case ALARM_CREATE:
        if (blueDown || redDown) {
            if (blueDown) {
                alarms.push_back(newAlarm);
            }

            newAlarm.hour = 6;
            newAlarm.minute = 0;
            newAlarm.weekends = false;
            createAlarmState = HOURS;
            screenState = CLOCK;
            delay(200);
        }

        switch (createAlarmState) {
        case HOURS:
            if (scrollLeft || scrollRight) {
                if (scrollLeft)
                    newAlarm.hour = newAlarm.hour > 0 ? newAlarm.hour - 1 : 23;
                else
                    newAlarm.hour = newAlarm.hour < 23 ? newAlarm.hour + 1 : 0;
                tft.fillRect(0, NEWHOUR_Y, SCREENWIDTH, CHAR_HEIGHT * 2, COLOUR_BACKGROUND);
                tft.setTextSize(2);
                tft.setTextColor(COLOUR_PRIMARY);
                tft.setCursor(NEWALARM_X, NEWHOUR_Y);
                tft.printf("[HOUR] %02d", newAlarm.hour);
                delay(150);
            } else if (keyDown) {
                createAlarmState = MINUTES;    

                tft.fillRect(0, NEWHOUR_Y, SCREENWIDTH, CHAR_HEIGHT * 2, COLOUR_BACKGROUND);
                tft.setTextSize(2);
                tft.setTextColor(COLOUR_SECONDARY);
                tft.setCursor(NEWALARM_X, NEWHOUR_Y);
                tft.printf("HOUR %02d", newAlarm.hour);

                tft.fillRect(0, NEWMINUTE_Y, SCREENWIDTH, CHAR_HEIGHT * 2, COLOUR_BACKGROUND);
                tft.setTextSize(2);
                tft.setTextColor(COLOUR_PRIMARY);
                tft.setCursor(NEWALARM_X, NEWMINUTE_Y);
                tft.printf("[MINUTE] %02d", newAlarm.minute);
                delay(200);
            }
            break;
        case MINUTES:
            if (scrollLeft || scrollRight) {
                if (scrollLeft)
                    newAlarm.minute = newAlarm.minute > 0 ? newAlarm.minute - 1 : 59;
                else
                    newAlarm.minute = newAlarm.minute < 59 ? newAlarm.minute + 1 : 0;
                tft.fillRect(0, NEWMINUTE_Y, SCREENWIDTH, CHAR_HEIGHT * 2, COLOUR_BACKGROUND);
                tft.setTextSize(2);
                tft.setTextColor(COLOUR_PRIMARY);
                tft.setCursor(NEWALARM_X, NEWMINUTE_Y);
                tft.printf("[MINUTE] %02d", newAlarm.minute);
                delay(200);
            } else if (keyDown) {
                createAlarmState = WEEKENDS;    

                tft.fillRect(0, NEWMINUTE_Y, SCREENWIDTH, CHAR_HEIGHT * 2, COLOUR_BACKGROUND);
                tft.setTextSize(2);
                tft.setTextColor(COLOUR_SECONDARY);
                tft.setCursor(NEWALARM_X, NEWMINUTE_Y);
                tft.printf("MINUTE %02d", newAlarm.minute);

                tft.fillRect(0, NEWWEEKENDS_Y, SCREENWIDTH, CHAR_HEIGHT * 2, COLOUR_BACKGROUND);
                tft.setTextSize(2);
                tft.setTextColor(COLOUR_PRIMARY);
                tft.setCursor(NEWALARM_X, NEWWEEKENDS_Y);
                tft.printf("[WEEKENDS] %c", newAlarm.weekends ? 'Y' : 'N');
            }
            break;
        case WEEKENDS:
            if (scrollLeft || scrollRight) {
                newAlarm.weekends = !newAlarm.weekends;
                tft.fillRect(0, NEWWEEKENDS_Y, SCREENWIDTH, CHAR_HEIGHT * 2, COLOUR_BACKGROUND);
                tft.setTextSize(2);
                tft.setTextColor(COLOUR_PRIMARY);
                tft.setCursor(NEWALARM_X, NEWWEEKENDS_Y);
                tft.printf("[WEEKENDS] %c", newAlarm.weekends ? 'Y' : 'N');
                delay(200);
            } else if (keyDown) {
                createAlarmState = HOURS;

                tft.fillRect(0, NEWHOUR_Y, SCREENWIDTH, CHAR_HEIGHT * 2, COLOUR_BACKGROUND);
                tft.setTextSize(2);
                tft.setTextColor(COLOUR_PRIMARY);
                tft.setCursor(NEWALARM_X, NEWHOUR_Y);
                tft.printf("[HOUR] %02d", newAlarm.hour);

                tft.fillRect(0, NEWWEEKENDS_Y, SCREENWIDTH, CHAR_HEIGHT * 2, COLOUR_BACKGROUND);
                tft.setTextSize(2);
                tft.setTextColor(COLOUR_SECONDARY);
                tft.setCursor(NEWALARM_X, NEWWEEKENDS_Y);
                tft.printf("WEEKENDS %c", newAlarm.weekends ? 'Y' : 'N');
                delay(200);
            }
            break;
        }
        break;
    case ALARM_LIST:
        if (redDown) {
            screenState = CLOCK;
            delay(200);
        } else if (blueDown) {
            screenState = ALARM_CREATE;
            delay(200);
        }

        if ((keyDown || scrollLeft || scrollRight) && !alarms.empty()) {
            if (alarms.size() == 1) {
                alarmListSelected = 0;
            }

            if (keyDown) {
                alarms.erase(alarms.begin() + alarmListSelected);
                if (alarmListSelected == alarms.size())
                    alarmListSelected--;
            } else if (scrollLeft) {
                if (alarms.size() > 1)
                    alarmListSelected = alarmListSelected > 0 ? alarmListSelected - 1 : alarms.size() - 1;
            } else if (scrollRight) {
                if (alarms.size() > 1)
                    alarmListSelected = alarmListSelected < alarms.size() - 1 ? alarmListSelected + 1 : 0;
            }

            tft.fillScreen(COLOUR_BACKGROUND);

            if (alarms.empty()) {
                tft.setTextSize(1);
                tft.setCursor(5, 5);
                tft.setTextColor(TFT_RED);
                tft.print("No alarms set!");
            } else {
                for (int i = 0; i < alarms.size(); i++) {
                    tft.setCursor(5, i * 10 + 5);
                    tft.setTextSize(1);
                    if (i == alarmListSelected) {
                        tft.setTextColor(COLOUR_PRIMARY);
                        tft.printf("- %02d : %02d %s", alarms[i].hour, alarms[i].minute, alarms[i].weekends ? "" : "(weekdays only)");
                    } else {
                        tft.setTextColor(COLOUR_SECONDARY);
                        tft.printf("%02d : %02d %s", alarms[i].hour, alarms[i].minute, alarms[i].weekends ? "" : "(weekdays only)");
                    }
                }
            }
            delay(200);
        }

        break;
    }
}


void kitty(void *params) {
    while (1) {
        prevFrame = currentFrame;
        currentFrame = currentFrame < FRAME_COUNT - 1 ? currentFrame + 1 : 0;
        kittoX = (kittoX + FRAME_WIDTH) < (SCREENWIDTH - 1) ? kittoX + 1 : 0;

        vTaskDelay(pdMS_TO_TICKS(frameTime));
    }
}

const String months[] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};
void updateTime() {
    // Serial.println("Fetching time");
    if (WiFi.status() != WL_CONNECTED) {
        // Serial.println("Failed to update time: no connection");
        return;
    }

    HTTPClient http;
    http.begin(timeApi);

    if (http.GET() <= 0) {
        // Serial.println("Failed to update time: HTTP GET failed");
        return;
    }

    String payload = http.getString();
    JsonDocument doc;
    DeserializationError error = deserializeJson(doc, payload);

    if (error) {
        // Serial.println("Failed to update time: deserializeJson() failed: ");
        // Serial.println(error.f_str());
        return;
    }

    timeInfo.year = doc["year"];
    timeInfo.month = months[doc["month"].as<int>() - 1];
    timeInfo.day = doc["day"];
    timeInfo.hour = doc["hour"];
    timeInfo.minute = doc["minute"];
    timeInfo.seconds = doc["seconds"];
    timeInfo.dayOfWeek = doc["dayOfWeek"].as<String>();

    // Serial.println("Successfully updated time");
}

unsigned long timer;
void tick(void *params) {
    while (1) {
        unsigned long now = millis();
        timer += now - prevMillis;
        prevMillis = now;

        if (timer > 999) {
            timeInfo.prevSeconds = timeInfo.seconds; 
            timeInfo.seconds++;
            timer -= 1000;
        }
        if (timeInfo.seconds > 59) {
            timeInfo.minute++;
            timeInfo.seconds = 0;
        }
        if (timeInfo.minute > 59) {
            timeInfo.hour++;
            timeInfo.minute = 0;
        }
        if (timeInfo.hour > 23) {
            timeInfo.day++;
            timeInfo.hour = 0;
        }
        vTaskDelay(100);
    }
}

void updateWeather(){
    // Serial.println("Fetching weather...");
    if (WiFi.status() != WL_CONNECTED) {
        // Serial.println("Failed to update weather: no connection");
        return;
    }

    HTTPClient http;
    http.begin(weatherApi);

    if (http.GET() <= 0) {
        // Serial.println("Failed to update weather: HTTP GET failed");
        return;
    }

    String payload = http.getString();
    JsonDocument doc;
    DeserializationError error = deserializeJson(doc, payload);

    if (error) {
        // Serial.println("Failed to update time: deserializeJson() failed: ");
        // Serial.println(error.f_str());
        return;
    }

    weatherInfo.weather = doc["weather"][0]["main"].as<String>();
    weatherInfo.tempMin = doc["main"]["temp_min"];
    weatherInfo.tempMax = doc["main"]["temp_max"];

    // Serial.println("Successfully updated weather");
}

void resyncTimeWeather(void *params) {
    while (1) {
        // Serial.println("Resynchronizing...");
        updateWeather();
        updateTime();
        vTaskDelay(pdMS_TO_TICKS(RESYNC_TIME_MS));
    }
}

Alarm *getActiveAlarm() {
    for (auto &alarm : alarms) {
        if (alarm.silenced) {
            if (timeInfo.hour - alarm.hour >= 1)
                alarm.silenced = false;
            continue;
        }
        if (alarm.hour != timeInfo.hour || alarm.minute != timeInfo.minute)
            continue;
        if (!alarm.weekends && (timeInfo.dayOfWeek == "Sunday" || timeInfo.dayOfWeek == "Saturday"))
            continue;
        return &alarm;
    }
    return nullptr;
}

#define C 523
#define D 587
#define E 659
#define G 784

struct Note {
  int freq;
  int duration; // ms
};

Note melody[] = {
    { C, 150 },
    { D, 150 },
    { E, 150 },
    { G, 150 },
    { E, 150 },
    { G, 300 }
};

const int melodyLength = sizeof(melody) / sizeof(Note);

int currentNote = 0;
unsigned long lastNote = 0;
bool playing = false;

void playRingtone() {
    if (!playing) {
        tone(BUZZER, melody[0].freq);
        lastNote = millis();
        playing = true;
        currentNote = 0;
    }

    if (playing && (millis() - lastNote >= melody[currentNote].duration)) {
        currentNote++;
        if (currentNote < melodyLength) {
            tone(BUZZER, melody[currentNote].freq); // play next note
            lastNote = millis();
        }
        else {
            noTone(BUZZER); // end of melody
            playing = false;
        }
    }
}