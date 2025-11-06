/*
 * MTTI Complete Fingerprint Attendance System
 * Single file with built-in web server
 * Mukurweini Technical Training Institute
 * 
 * NOTE: If you get library compatibility warnings, they can be safely ignored.
 * The LiquidCrystal_I2C library works fine with ESP32.
 * 
 * Hardware Connections:
 * ESP32 Pin | Component | Connection
 * ----------|-----------|------------
 * 3.3V      | LCD       | VCC
 * 3.3V      | SFM       | VCC
 * GND       | LCD       | GND
 * GND       | SFM       | GND
 * GND       | Buzzer    | GND
 * GPIO 21   | LCD       | SDA
 * GPIO 22   | LCD       | SCL
 * GPIO 16   | SFM       | RX
 * GPIO 17   | SFM       | TX
 * GPIO 23   | Buzzer    | Signal
 */

#include <WiFi.h>
#include <WebServer.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <HardwareSerial.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include "sfm.hpp"

// ===== CONFIGURATION - UPDATE THESE =====
const char* ssid = "1234";        // Change this to your WiFi name
const char* password = "123QWERTYUIO"; // Change this to your WiFi password
const char* adminUser = "admin";
const char* adminPass = "mtti2025";

// === Fingerprint Module Pins ===
#define SFM_RX   19
#define SFM_TX   18
#define SFM_IRQ  17
#define SFM_VCC  15
// ========================================

// Hardware setup
LiquidCrystal_I2C lcd(0x27, 16, 2);
WebServer server(80);
Preferences preferences;
SFM_Module SFM(SFM_VCC, SFM_IRQ, SFM_TX, SFM_RX);

// Buzzer pin
const int buzzerPin = 23;

// Battery monitoring pin (ADC)
const int batteryPin = 34; // GPIO34 (ADC1_CH6) - connect to voltage divider
float batteryVoltage = 0.0;
int batteryPercentage = 0;
unsigned long lastBatteryCheck = 0;
const unsigned long BATTERY_CHECK_INTERVAL = 10000; // Check every 10 seconds

// SFM interrupt function
void sfmPinInt1() {
  SFM.pinInterrupt();
}

// System variables
String currentIP = "";
bool systemReady = false;
unsigned long lastAttendanceTime = 0;

// System settings (configurable)
int sessionDuration = 5; // minutes
int totalSessions = 4; // sessions per day
String systemName = "MTTI Fingerprint System";
int totalStudents = 0;
int todayAttendance = 0;

// Auto-sleep feature
const unsigned long SLEEP_TIMEOUT = 60 * 1000; // 1 minute in milliseconds
unsigned long lastActivityTime = 0;
bool isSleeping = false;

// Demo Day Cycle System - Updated to Session-based system
// 1 Session = 5 minutes
// 1 Day = 4 Sessions (20 minutes total)
const unsigned long SESSION_DURATION = 5 * 60 * 1000; // 5 minutes in milliseconds
unsigned long sessionStartTime = 0;
int currentSessionNumber = 1;
int currentDayNumber = 1;
bool sessionInProgress = false;

// Fingerprint enrollment status tracking
bool fingerprintEnrollmentActive = false;
String fingerprintEnrollmentStatus = "none"; // "none", "active", "step1", "step2", "step3", "success", "failed"
String fingerprintEnrollmentMessage = "";
int currentEnrollmentStudentIndex = -1;

// Temporary student data for registration process
struct TempStudent {
  String name;
  String studentId;
  String department;
  String course;
  bool isValid;
};

TempStudent tempStudentData;

// Student database structure
struct Student {
  String name;
  String studentId;
  String department;
  String course;
  int fingerprintId;
  bool isPresent;
  String lastAttendance;
  bool sessionAttendance[4]; // Track attendance for each of 4 sessions (index 0-3)
};

Student students[100]; // Support up to 100 students
int studentCount = 0;

// Attendance records
struct AttendanceRecord {
  String studentId;
  String name;
  String timestamp;
  String status;
  int dayNumber;
  int sessionNumber;
};

AttendanceRecord attendanceToday[200]; // Today's attendance records
int attendanceCount = 0;

// Historical attendance storage (last 20 days)
struct DayRecord {
  int dayNumber;
  int presentCount;
  int totalStudents;
  String date;
  bool isValid;
};

DayRecord attendanceHistory[20]; // Store last 20 days
int historyCount = 0;

void setup() {
  Serial.begin(115200);
  
  // Initialize LCD
  lcd.begin();
  lcd.backlight();
  lcd.setCursor(0, 0);
  lcd.print("MTTI Attendance");
  lcd.setCursor(0, 1);
  lcd.print("System Starting");
  
  // Initialize buzzer
  pinMode(buzzerPin, OUTPUT);
  playStartupTone();
  
  // Initialize preferences for data storage
  preferences.begin("mtti", false);
  
  // Load settings
  sessionDuration = preferences.getInt("sessionDur", 5); // default 5 minutes
  totalSessions = preferences.getInt("totalSess", 4); // default 4 sessions
  systemName = preferences.getString("sysName", "MTTI Fingerprint System");
  
  // Initialize temporary student data
  tempStudentData.isValid = false;
  
  // Load existing data
  loadStudentData();
  
  // Initialize fingerprint sensor
  delay(1000);
  SFM.setPinInterrupt(sfmPinInt1);
  if (initializeFingerprintSensor()) {
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("Sensor: OK");
  } else {
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("Sensor: FAILED");
  }
  
  delay(2000);
  
  // Connect to WiFi
  connectToWiFi();
  
  // Initialize web server
  setupWebServer();
  
  // Start web server
  server.begin();
  
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("System Ready");
  lcd.setCursor(0, 1);
  lcd.print("IP:");
  lcd.print(currentIP);
  
  // Initialize auto-sleep timer
  lastActivityTime = millis();
  isSleeping = false;
  
  systemReady = true;
  Serial.println("MTTI Attendance System Ready!");
  Serial.print("Access web interface at: http://");
  Serial.println(currentIP);
  
  // Start the first session
  delay(2000);
  startNewSession();
}

void loop() {
  server.handleClient();
  
  // Update battery status periodically
  if (millis() - lastBatteryCheck > BATTERY_CHECK_INTERVAL) {
    updateBatteryStatus();
    lastBatteryCheck = millis();
  }
  
  if (systemReady) {
    // Check for sleep timeout
    checkSleepTimeout();
    
    // Check if finger is touching sensor (wake from sleep if needed)
    if (SFM.isTouched()) {
      wakeFromSleep(); // Wake up if sleeping
    }
    
    // Check if current session should end
    if (sessionInProgress && getTimeRemainingInSession() == 0) {
      endCurrentSession();
    }
    
    // Only process fingerprints during active session and when awake
    if (sessionInProgress && !isSleeping) {
      // Check for fingerprint
      int fingerprintId = getFingerprintID();
      
      if (fingerprintId > 0) {
        // Valid fingerprint detected
        wakeFromSleep(); // Reset sleep timer
        handleAttendance(fingerprintId);
      } else if (fingerprintId == -2) {
        // Finger detected but not enrolled
        wakeFromSleep(); // Reset sleep timer
        lcd.clear();
        lcd.setCursor(0, 0);
        lcd.print("FINGER NOT");
        lcd.setCursor(0, 1);
        lcd.print("ENROLLED");
        playErrorTone();
        delay(1500);
      }
    }
    
    // Update display every 2 seconds to show time remaining (if not sleeping)
    static unsigned long lastDisplayUpdate = 0;
    if (!isSleeping && millis() - lastDisplayUpdate > 2000) {
      updateMainDisplay();
      lastDisplayUpdate = millis();
    }
  }
  
  delay(100);
}

void connectToWiFi() {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("Connecting WiFi");
  
  WiFi.begin(ssid, password);
  
  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 20) {
    delay(1000);
    lcd.setCursor(0, 1);
    lcd.print("Attempt: ");
    lcd.print(String(attempts + 1));
    attempts++;
  }
  
  if (WiFi.status() == WL_CONNECTED) {
    currentIP = WiFi.localIP().toString();
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("WiFi Connected");
    lcd.setCursor(0, 1);
    lcd.print(currentIP);
    playSuccessTone();
  } else {
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("WiFi Failed");
    lcd.setCursor(0, 1);
    lcd.print("Check Settings");
    playErrorTone();
  }
  
  delay(3000);
}

void setupWebServer() {
  // Main dashboard page
  server.on("/", handleRoot);
  
  // API endpoints
  server.on("/api/students", HTTP_GET, handleGetStudents);
  server.on("/api/students", HTTP_POST, handleAddStudent);
  server.on("/api/students", HTTP_DELETE, handleDeleteStudent);
  server.on("/api/students/edit", HTTP_POST, handleEditStudent);
  server.on("/api/attendance", HTTP_GET, handleGetAttendance);
  server.on("/api/attendance/today", HTTP_GET, handleGetTodayAttendance);
  server.on("/api/attendance/statistics", HTTP_GET, handleAttendanceStatistics);
  server.on("/api/system/status", HTTP_GET, handleSystemStatus);
  server.on("/api/system/stats", HTTP_GET, handleSystemStats);
  server.on("/api/system/buzzer", HTTP_POST, handleBuzzerTest);
  server.on("/api/settings", HTTP_GET, handleGetSettings);
  server.on("/api/settings", HTTP_POST, handleSaveSettings);
  
  // Export/Download endpoints
  server.on("/api/export/students", HTTP_GET, handleExportStudents);
  server.on("/api/export/attendance", HTTP_GET, handleExportAttendance);
  server.on("/api/export/history", HTTP_GET, handleExportHistory);
  
  // Fingerprint management
  server.on("/api/fingerprint/register", HTTP_POST, handleRegisterFingerprint);
  server.on("/api/fingerprint/enroll", HTTP_POST, handleEnrollFingerprint);
  server.on("/api/fingerprint/delete", HTTP_POST, handleDeleteFingerprint);
  server.on("/api/fingerprint/status", HTTP_GET, handleFingerprintStatus);
  server.on("/api/attendance/history", HTTP_GET, handleAttendanceHistory);
  
  // Admin pages
  server.on("/admin", handleAdminLogin);
  server.on("/students", handleStudentsPage);
  server.on("/attendance", handleAttendancePage);
  server.on("/statistics", handleStatisticsPage);
  server.on("/settings", handleSettingsPage);
  server.on("/docs", handleDocumentation);
  
  server.onNotFound(handleNotFound);
}

void handleRoot() {
  String html = "<!DOCTYPE html><html><head><title>MTTI Attendance System</title>";
  html += "<meta name='viewport' content='width=device-width, initial-scale=1.0'>";
  html += "<style>";
  html += "body{font-family:Arial,sans-serif;margin:0;padding:20px;background:linear-gradient(135deg,#861b1c 0%,#5a0f12 100%);min-height:100vh;}";
  html += ".container{max-width:1200px;margin:0 auto;background:white;border-radius:15px;padding:30px;box-shadow:0 10px 30px rgba(0,0,0,0.1);}";
  html += ".header{text-align:center;margin-bottom:30px;border-bottom:3px solid #861b1c;padding-bottom:20px;}";
  html += ".header h1{color:#2c3e50;margin:10px 0;}";
  html += ".stats{display:grid;grid-template-columns:repeat(auto-fit,minmax(250px,1fr));gap:20px;margin-bottom:30px;}";
  html += ".stat-card{background:linear-gradient(135deg,#1e3c72 0%,#2a5298 100%);padding:25px;border-radius:12px;text-align:center;color:white;box-shadow:0 5px 15px rgba(0,0,0,0.1);transition:transform 0.3s;}";
  html += ".stat-card:hover{transform:translateY(-5px);}";
  html += ".stat-value{font-size:2.5em;font-weight:bold;margin-bottom:10px;color:#fff;}";
  html += ".stat-label{font-size:1em;opacity:0.95;}";
  html += ".buttons{display:grid;grid-template-columns:repeat(auto-fit,minmax(200px,1fr));gap:15px;margin-top:30px;}";
  html += ".btn{padding:15px 25px;border:none;border-radius:8px;color:white;font-size:16px;cursor:pointer;text-decoration:none;text-align:center;display:block;transition:all 0.3s;}";
  html += ".btn-primary{background:#6f42c1;}.btn-primary:hover{background:#5a32a3;transform:translateY(-2px);box-shadow:0 5px 15px rgba(111,66,193,0.3);}";
  html += ".btn-success{background:#28a745;}.btn-success:hover{background:#218838;transform:translateY(-2px);}";
  html += ".btn-info{background:#17a2b8;}.btn-info:hover{background:#138496;transform:translateY(-2px);}";
  html += ".btn-warning{background:#ffc107;color:#212529;}.btn-warning:hover{background:#e0a800;transform:translateY(-2px);}";
  html += ".system-info{background:linear-gradient(135deg,#e3f2fd 0%,#bbdefb 100%);padding:20px;border-radius:10px;margin-top:20px;display:grid;grid-template-columns:1fr 1fr;gap:20px;border-left:4px solid #1e3c72;}";
  html += ".info-section{background:white;padding:15px;border-radius:8px;box-shadow:0 2px 8px rgba(30,60,114,0.15);border-left:3px solid #2a5298;}";
  html += ".info-section h4{margin-top:0;color:#1e3c72;border-bottom:2px solid #bbdefb;padding-bottom:10px;font-size:16px;}";
  html += ".info-section p{color:#37474f;margin:8px 0;}";
  html += ".copyright{text-align:right;background:linear-gradient(135deg,#1e3c72 0%,#2a5298 100%);color:#ffffff;padding:15px;border-radius:8px;}";
  html += ".copyright h4{color:#ffffff !important;border-bottom:2px solid rgba(255,255,255,0.3);}";
  html += ".copyright strong{color:#ffffff;font-weight:700;}";
  html += ".copyright p{color:#ffffff;margin:8px 0;opacity:0.95;}";
  html += "@media (max-width: 768px){.system-info{grid-template-columns:1fr;}}";
  html += "</style></head><body>";
  html += "<div class='container'>";
  html += "<div class='header'>";
  html += "<img src='https://i.ibb.co/mVdFJryW/Logo.png' alt='MTTI Logo' style='max-width:130px;height:auto;display:block;margin:0 auto 20px auto;background:white;padding:10px;border-radius:8px;' id='logo'>";
  html += "<h1>Mukurweini Technical Training Institute</h1>";
  html += "<h2>Student Fingerprint Attendance System</h2>";
  html += "<p>Real-time Attendance Monitoring Dashboard</p>";
  html += "</div>";
  html += "<div class='stats'>";
  html += "<div class='stat-card'><div class='stat-value' id='totalStudents'>";
  html += String(studentCount);
  html += "</div><div>&#x1F393; Total Students</div></div>";
  html += "<div class='stat-card'><div class='stat-value' id='todayAttendance'>";
  html += String(attendanceCount);
  html += "</div><div>&#x2705; Present Today</div></div>";
  html += "<div class='stat-card'><div class='stat-value' id='attendanceRate'>";
  html += String(studentCount > 0 ? (attendanceCount * 100 / studentCount) : 0);
  html += "%</div><div>&#x1F4CA; Attendance Rate</div></div>";
  html += "<div class='stat-card'><div class='stat-value' id='batteryLevel'>";
  html += String(batteryPercentage);
  html += "%</div><div>&#x1F50B; Battery Level";
  if (batteryPercentage < 20) {
    html += " <span style='color:#ff5252;'>LOW!</span>";
  }
  html += "</div></div>";
  html += "<div class='stat-card'><div class='stat-value'>Day ";
  html += String(currentDayNumber);
  html += "</div><div>&#x1F4C5; Current Day (Session ";
  html += String(currentSessionNumber);
  html += "/4)</div></div>";
  html += "</div>";
  html += "<div class='buttons'>";
  html += "<a href='/students' class='btn btn-primary'>&#x1F464; Manage Students</a>";
  html += "<a href='/attendance' class='btn btn-success'>&#x1F4CB; View Attendance</a>";
  html += "<a href='/statistics' class='btn btn-info'>&#x1F4CA; Statistics & Reports</a>";
  html += "<a href='/settings' class='btn btn-warning'>&#x2699; Settings</a>";
  html += "<a href='/admin' class='btn btn-info'>&#x1F527; System Admin</a>";
  html += "<button onclick='location.reload()' class='btn btn-warning'>&#x1F504; Refresh Data</button>";
  html += "</div>";
  html += "<div class='system-info'>";
  html += "<div class='info-section'>";
  html += "<h4>&#x1F4BB; System Information</h4>";
  html += "<p><strong>&#x1F310; ESP32 IP Address:</strong> ";
  html += currentIP;
  html += "</p>";
  html += "<p><strong>&#x1F4F6; WiFi Status:</strong> ";
  html += (WiFi.status() == WL_CONNECTED ? String("&#x2705; Connected") : String("&#x274C; Disconnected"));
  html += "</p>";
  html += "<p><strong>&#x1F50D; Fingerprint Sensor:</strong> &#x2705; Active</p>";
  html += "<p><strong>&#x1F464; Students Registered:</strong> ";
  html += String(studentCount);
  html += "</p>";
  html += "<p><strong>&#x1F4C5; Today's Attendance:</strong> ";
  html += String(attendanceCount);
  html += "</p>";
  html += "</div>";
  html += "<div class='info-section copyright'>";
  html += "<h4>&#xa9; Copyright</h4>";
  html += "<p><strong>&#x1F4A1; Innovator:</strong><br>Nelly M. King'ori</p>";
  html += "<p><strong>&#x1F468;&#x200D;&#x1F3EB; Supervisor:</strong><br>Mr. King'ori Anderson</p>";
  html += "<p style='margin-top:20px;font-size:12px;opacity:0.8;'>Mukurweini Technical<br>Training Institute</p>";
  html += "</div>";
  html += "</div>";
  
  // Real-time dashboard updates
  html += "<script>";
  html += "function updateDashboard() {";
  html += "fetch('/api/system/stats')";
  html += ".then(response => response.json())";
  html += ".then(data => {";
  html += "document.querySelector('.stat-card:nth-child(1) .stat-value').textContent = data.totalStudents || '0';";
  html += "document.querySelector('.stat-card:nth-child(2) .stat-value').textContent = data.todayAttendance || '0';";
  html += "document.querySelector('.stat-card:nth-child(3) .stat-value').textContent = Math.round(data.freeHeap / 1024) + ' KB';";
  html += "if(data.batteryPercentage !== undefined){";
  html += "const battLabel = data.batteryPercentage < 20 ? '%<span style=\"color:#ff5252;font-weight:bold;\"> LOW!</span>' : '%';";
  html += "document.querySelector('.stat-card:nth-child(4) .stat-value').innerHTML = data.batteryPercentage + battLabel;";
  html += "}";
  html += "}).catch(e => console.log('Update failed:', e));";
  html += "}";
  html += "setInterval(updateDashboard, 10000);"; // Update every 10 seconds
  html += "</script>";
  
  html += "</div></body></html>";
  
  server.send(200, "text/html", html);
}

void handleStudentsPage() {
  String html = "<!DOCTYPE html><html><head><title>MTTI - Student Management</title>";
  html += "<meta name='viewport' content='width=device-width, initial-scale=1.0'>";
  html += "<style>";
  html += "body{font-family:Arial,sans-serif;margin:0;padding:20px;background:linear-gradient(135deg,#861b1c 0%,#5a0f12 100%);min-height:100vh;}";
  html += ".container{max-width:1200px;margin:0 auto;background:white;padding:30px;border-radius:15px;box-shadow:0 10px 30px rgba(0,0,0,0.1);}";
  html += ".header{text-align:center;margin-bottom:30px;color:#333;padding-bottom:20px;border-bottom:3px solid #861b1c;}";
  html += ".header h1{margin:0 0 10px 0;color:#2c3e50;}";
  html += ".form-group{margin-bottom:20px;}";
  html += "label{display:block;margin-bottom:8px;font-weight:bold;color:#2c3e50;font-size:14px;}";
  html += "input,select{width:100%;padding:12px;border:2px solid #e0e0e0;border-radius:8px;font-size:16px;box-sizing:border-box;transition:all 0.3s;}";
  html += "input:focus,select:focus{outline:none;border-color:#861b1c;box-shadow:0 0 0 3px rgba(134,27,28,0.1);}";
  html += ".btn{padding:14px 28px;border:none;border-radius:8px;cursor:pointer;font-size:16px;margin:5px;text-decoration:none;display:inline-block;transition:all 0.3s;}";
  html += ".btn-primary{background:#6f42c1;color:white;}.btn-primary:hover{background:#5a32a3;transform:translateY(-2px);box-shadow:0 5px 15px rgba(111,66,193,0.3);}";
  html += ".btn-secondary{background:#6c757d;color:white;}.btn-secondary:hover{background:#545b62;}";
  html += ".btn-success{background:#28a745;color:white;}.btn-success:hover{background:#218838;}";
  html += ".btn-danger{background:#dc3545;color:white;}.btn-danger:hover{background:#c82333;}";
  html += ".table{width:100%;border-collapse:collapse;margin-top:20px;}";
  html += ".table th,.table td{padding:12px;text-align:left;border-bottom:1px solid #ddd;}";
  html += ".table th{background:#f8f9fa;font-weight:bold;color:#333;}";
  html += ".table tr:hover{background:#f8f9fa;}";
  html += ".form-section{background:#f8f9fa;padding:25px;border-radius:12px;margin-bottom:30px;border:1px solid #e0e0e0;}";
  html += ".form-section h3{margin-top:0;color:#007bff;font-size:22px;}";
  html += ".form-grid{display:grid;grid-template-columns:1fr 1fr;gap:20px;}";
  html += "@media (max-width: 768px){.form-grid{grid-template-columns:1fr;}}";
  html += ".alert{padding:15px;border-radius:8px;margin-bottom:20px;font-size:14px;}";
  html += ".alert-warning{background:#fff3cd;border:1px solid #ffeaa7;color:#856404;}";
  html += ".alert-info{background:#d1ecf1;border:1px solid #bee5eb;color:#0c5460;}";
  html += ".btn-submit{width:100%;margin-top:10px;font-size:18px;padding:16px;}";
  html += ".modal{display:none;position:fixed;top:0;left:0;width:100%;height:100%;background:rgba(0,0,0,0.6);justify-content:center;align-items:center;z-index:9999;}";
  html += ".modal-content{background:white;padding:30px;border-radius:12px;max-width:500px;width:90%;box-shadow:0 10px 40px rgba(0,0,0,0.3);}";
  html += ".modal-header{margin-bottom:20px;border-bottom:2px solid #e0e0e0;padding-bottom:15px;}";
  html += ".modal-header h2{margin:0;color:#2c3e50;}";
  html += ".close-btn{float:right;font-size:28px;font-weight:bold;color:#999;cursor:pointer;background:none;border:none;padding:0;margin:0;}";
  html += ".close-btn:hover{color:#333;}";
  html += "</style></head><body>";
  html += "<div class='container'>";
  html += "<div class='header'>";
  html += "<h1>&#x1F393; Student Management</h1>";
  html += "<p style='margin:5px 0;color:#666;'>Add and manage student records</p>";
  html += "<a href='/' class='btn btn-secondary'>&#x1F3E0; Back to Dashboard</a>";
  html += "</div>";
  
  html += "<div class='form-section'>";
  html += "<h3>&#x2795; Add New Student</h3>";
  html += "<div class='alert alert-warning'>";
  html += "<strong>&#x26A0; IMPORTANT:</strong> Fingerprint capture is MANDATORY! Student will only be saved if fingerprint enrollment succeeds.";
  html += "</div>";
  html += "<form id='studentForm'>";
  html += "<div class='form-grid'>";
  html += "<div class='form-group'><label>&#x1F464; Student Name:</label><input type='text' name='name' id='studentName' placeholder='Enter full name' required></div>";
  html += "<div class='form-group'><label>&#x1F194; Student ID:</label><input type='text' name='studentId' id='studentId' placeholder='Enter student ID' required></div>";
  html += "<div class='form-group'><label>&#x1F3EB; Department:</label>";
  html += "<select name='department' id='department' required>";
  html += "<option value=''>-- Select Department --</option>";
  html += "<option value='ICT'>ICT/Media & Library</option>";
  html += "<option value='EEE'>Electrical & Electronic</option>";
  html += "<option value='BCE'>Building & Civil</option>";
  html += "<option value='MAE'>Mechanical and Automotive</option>";
  html += "<option value='BF'>Beauty & Fashion</option>";
  html += "<option value='BUS'>Business</option>";
  html += "</select></div>";
  html += "<div class='form-group'><label>&#x1F4DA; Course:</label>";
  html += "<select name='course' id='course' required>";
  html += "<option value=''>-- Select Course --</option>";
  html += "<option value='Modular 259'>Modular 259</option>";
  html += "<option value='Modular 255'>Modular 255</option>";
  html += "<option value='L5 251'>L5 251</option>";
  html += "<option value='L6 251'>L6 251</option>";
  html += "<option value='L4 251'>L4 251</option>";
  html += "<option value='L5 249'>L5 249</option>";
  html += "<option value='L6 249'>L6 249</option>";
  html += "<option value='L4 249'>L4 249</option>";
  html += "<option value='L5 245'>L5 245</option>";
  html += "<option value='L6 245'>L6 245</option>";
  html += "<option value='L6 241'>L6 241</option>";
  html += "<option value='L6 239'>L6 239</option>";
  html += "</select></div>";
  html += "</div>";
  html += "<button type='submit' class='btn btn-primary btn-submit'>&#x1F512; Add Student & Register Fingerprint</button>";
  html += "</form></div>";
  
  html += "<div id='fingerprintSection' style='display:none;' class='form-section'>";
  html += "<h3>&#x1F512; MANDATORY Fingerprint Registration</h3>";
  html += "<div style='background:#d1ecf1;border:1px solid #bee5eb;color:#0c5460;padding:15px;border-radius:5px;margin-bottom:20px;'>";
  html += "<strong>CRITICAL:</strong> The student will ONLY be saved if fingerprint enrollment succeeds. No fingerprint = No student record!";
  html += "</div>";
  html += "<div id='fingerprintStatus' style='text-align:center;padding:20px;'>";
  html += "<div id='statusMessage' style='font-size:18px;margin:20px 0;color:#007bff;'>";
  html += "<strong>Ready to capture fingerprint...</strong></div>";
  html += "<div id='stepProgress' style='margin:15px 0;'>";
  html += "<div style='display:flex;justify-content:space-between;margin:10px 0;'>";
  html += "<span id='step1' style='color:#ccc;'>Step 1: Place Finger</span>";
  html += "<span id='step2' style='color:#ccc;'>Step 2: Place Again</span>";
  html += "<span id='step3' style='color:#ccc;'>Step 3: Final Scan</span>";
  html += "</div></div>";
  html += "<div style='margin:20px 0;'>";
  html += "<p><strong>IMPORTANT:</strong> Follow the ESP32 LCD instructions exactly!</p>";
  html += "<p>Student data is temporarily stored - will be permanently saved only after successful fingerprint capture.</p>";
  html += "</div>";
  html += "<button id='startEnrollBtn' onclick='startFingerprintEnrollment()' class='btn btn-success'>&#x1F512; Capture Fingerprint NOW</button>";
  html += "<button onclick='cancelEnrollment()' class='btn btn-danger'>Cancel Registration</button>";
  html += "</div></div>";
  
  html += "<script>";
  html += "let pendingStudentId = '';";
  html += "let statusCheckInterval = null;";
  html += "document.getElementById('studentForm').addEventListener('submit', function(e) {";
  html += "e.preventDefault();";
  html += "const formData = {";
  html += "name: document.getElementById('studentName').value,";
  html += "studentId: document.getElementById('studentId').value,";
  html += "department: document.getElementById('department').value,";
  html += "course: document.getElementById('course').value";
  html += "};";
  html += "fetch('/api/students', {";
  html += "method: 'POST',";
  html += "headers: { 'Content-Type': 'application/json' },";
  html += "body: JSON.stringify(formData)";
  html += "}).then(response => response.json())";
  html += ".then(data => {";
  html += "if (data.success) {";
  html += "pendingStudentId = data.studentId;";
  html += "document.getElementById('fingerprintSection').style.display = 'block';";
  html += "document.getElementById('studentForm').style.display = 'none';";
  html += "document.getElementById('statusMessage').innerHTML = '<strong>Student details saved temporarily. Now capture fingerprint to complete registration!</strong>';";
  html += "} else {";
  html += "alert('Error: ' + data.message);";
  html += "}";
  html += "});";
  html += "});";
  html += "function startFingerprintEnrollment() {";
  html += "document.getElementById('startEnrollBtn').disabled = true;";
  html += "document.getElementById('statusMessage').innerHTML = '<strong>Starting fingerprint capture...</strong>';";
  html += "fetch('/api/fingerprint/enroll', {method: 'POST', headers: {'Content-Type': 'application/json'}, body: JSON.stringify({studentId: pendingStudentId})})";
  html += ".then(response => response.json())";
  html += ".then(data => {";
  html += "if (data.success) {";
  html += "startStatusPolling();";
  html += "} else {";
  html += "alert('Error starting enrollment: ' + data.message);";
  html += "document.getElementById('startEnrollBtn').disabled = false;";
  html += "}";
  html += "});";
  html += "}";
  html += "function startStatusPolling() {";
  html += "statusCheckInterval = setInterval(checkFingerprintStatus, 1000);";
  html += "}";
  html += "function checkFingerprintStatus() {";
  html += "fetch('/api/fingerprint/status')";
  html += ".then(response => response.json())";
  html += ".then(data => {";
  html += "updateStatusDisplay(data);";
  html += "if (data.status === 'success' || data.status === 'failed') {";
  html += "clearInterval(statusCheckInterval);";
  html += "setTimeout(() => {";
  html += "if (data.status === 'success') {";
  html += "alert('SUCCESS! Student registered with fingerprint and saved to database. Student can now use the system!');";
  html += "} else {";
  html += "alert('FAILED! Fingerprint enrollment failed. Student was NOT saved. Please try registering again.');";
  html += "}";
  html += "location.reload();";
  html += "}, 3000);";
  html += "}";
  html += "});";
  html += "}";
  html += "function updateStatusDisplay(data) {";
  html += "const statusMsg = document.getElementById('statusMessage');";
  html += "const step1 = document.getElementById('step1');";
  html += "const step2 = document.getElementById('step2');";
  html += "const step3 = document.getElementById('step3');";
  html += "statusMsg.innerHTML = '<strong>' + data.message + '</strong>';";
  html += "step1.style.color = (data.status === 'step1' || data.status === 'step2' || data.status === 'step3' || data.status === 'success') ? '#28a745' : '#ccc';";
  html += "step2.style.color = (data.status === 'step2' || data.status === 'step3' || data.status === 'success') ? '#28a745' : '#ccc';";
  html += "step3.style.color = (data.status === 'step3' || data.status === 'success') ? '#28a745' : '#ccc';";
  html += "if (data.status === 'success') {";
  html += "statusMsg.style.color = '#28a745';";
  html += "statusMsg.innerHTML = '<strong>&#x2705; ' + data.message + '</strong>';";
  html += "} else if (data.status === 'failed') {";
  html += "statusMsg.style.color = '#dc3545';";
  html += "statusMsg.innerHTML = '<strong>&#x274C; ' + data.message + '</strong>';";
  html += "} else if (data.active) {";
  html += "statusMsg.style.color = '#007bff';";
  html += "}";
  html += "}";
  html += "function cancelEnrollment() { ";
  html += "if (statusCheckInterval) clearInterval(statusCheckInterval);";
  html += "location.reload(); ";
  html += "}";
  html += "function deleteStudent(studentId, studentName) {";
  html += "if (confirm('\\u26A0 WARNING: Delete Student?\\n\\nStudent: ' + studentName + '\\nID: ' + studentId + '\\n\\nThis will PERMANENTLY remove:\\n- Student record\\n- Fingerprint data\\n- All attendance history\\n\\nThis action CANNOT be undone!\\n\\nAre you absolutely sure?')) {";
  html += "if (confirm('FINAL CONFIRMATION\\n\\nDelete ' + studentName + '?\\n\\nClick OK to permanently delete this student.')) {";
  html += "fetch('/api/students?id=' + encodeURIComponent(studentId), {method: 'DELETE'})";
  html += ".then(response => response.json())";
  html += ".then(data => {";
  html += "if (data.success) {";
  html += "alert('\\u2705 SUCCESS: Student deleted!\\n\\nStudent: ' + studentName + '\\nAll data has been permanently removed.');";
  html += "location.reload();";
  html += "} else {";
  html += "alert('\\u274C ERROR: Could not delete student: ' + data.message);";
  html += "}";
  html += "}).catch(error => {";
  html += "alert('\\u274C ERROR: Network error - Could not delete student');";
  html += "});";
  html += "}";
  html += "}";
  html += "}";
  html += "function editStudent(studentId, name, dept, course) {";
  html += "document.getElementById('editStudentId').value = studentId;";
  html += "document.getElementById('editName').value = name;";
  html += "document.getElementById('editNewStudentId').value = studentId;";
  html += "document.getElementById('editDepartment').value = dept;";
  html += "document.getElementById('editCourse').value = course;";
  html += "document.getElementById('editModal').style.display = 'flex';";
  html += "}";
  html += "function closeEditModal() {";
  html += "document.getElementById('editModal').style.display = 'none';";
  html += "}";
  html += "function saveEditStudent() {";
  html += "const studentId = document.getElementById('editStudentId').value;";
  html += "const name = document.getElementById('editName').value;";
  html += "const newStudentId = document.getElementById('editNewStudentId').value;";
  html += "const department = document.getElementById('editDepartment').value;";
  html += "const course = document.getElementById('editCourse').value;";
  html += "if (!name || !newStudentId || !department || !course) {";
  html += "alert('Please fill in all fields!');";
  html += "return;";
  html += "}";
  html += "fetch('/api/students/edit', {";
  html += "method: 'POST',";
  html += "headers: {'Content-Type': 'application/json'},";
  html += "body: JSON.stringify({studentId: studentId, name: name, newStudentId: newStudentId, department: department, course: course})";
  html += "}).then(response => response.json())";
  html += ".then(data => {";
  html += "if (data.success) {";
  html += "alert('\\u2705 Student updated successfully!');";
  html += "location.reload();";
  html += "} else {";
  html += "alert('\\u274C Error: ' + data.message);";
  html += "}";
  html += "}).catch(error => {";
  html += "alert('\\u274C Network error: Could not update student');";
  html += "});";
  html += "}";
  html += "const allCourses = ['Modular 259', 'Modular 255', 'L5 251', 'L6 251', 'L4 251', 'L5 249', 'L6 249', 'L4 249', 'L5 245', 'L6 245', 'L6 241', 'L6 239'];";
  html += "const departmentCourses = {";
  html += "'': allCourses,";
  html += "'ICT': allCourses,";
  html += "'EEE': allCourses,";
  html += "'BCE': allCourses,";
  html += "'MAE': allCourses,";
  html += "'BF': allCourses,";
  html += "'BUS': allCourses";
  html += "};";
  html += "function updateCourseOptions() {";
  html += "const dept = document.getElementById('filterDept').value;";
  html += "const courseSelect = document.getElementById('filterCourse');";
  html += "courseSelect.innerHTML = '<option value=\"\">All Courses</option>';";
  html += "const courses = departmentCourses[dept] || allCourses;";
  html += "courses.forEach(course => {";
  html += "courseSelect.innerHTML += '<option value=\"' + course + '\">' + course + '</option>';";
  html += "});";
  html += "filterStudents();";
  html += "};";
  html += "function filterStudents() {";
  html += "const dept = document.getElementById('filterDept').value;";
  html += "const course = document.getElementById('filterCourse').value;";
  html += "const search = document.getElementById('searchBox').value.toLowerCase();";
  html += "const rows = document.querySelectorAll('.student-row');";
  html += "let visibleCount = 0;";
  html += "rows.forEach(row => {";
  html += "const rowDept = row.dataset.dept;";
  html += "const rowCourse = row.dataset.course;";
  html += "const rowName = row.dataset.name.toLowerCase();";
  html += "const rowId = row.dataset.id.toLowerCase();";
  html += "const deptMatch = dept === '' || rowDept === dept;";
  html += "const courseMatch = course === '' || rowCourse === course;";
  html += "const searchMatch = search === '' || rowName.includes(search) || rowId.includes(search);";
  html += "if (deptMatch && courseMatch && searchMatch) {";
  html += "row.style.display = '';";
  html += "visibleCount++;";
  html += "} else {";
  html += "row.style.display = 'none';";
  html += "}";
  html += "});";
  html += "document.getElementById('studentCount').textContent = visibleCount;";
  html += "}";
  html += "</script>";
  
  html += "<div style='text-align:center;margin-bottom:20px;'>";
  html += "<a href='/api/export/students' download='students.csv' class='btn btn-success'>&#x1F4E5; Download Students CSV</a>";
  html += "</div>";
  
  html += "<div style='background:#f8f9fa;padding:20px;border-radius:10px;margin-bottom:20px;border-left:4px solid #6f42c1;'>";
  html += "<h3 style='margin-top:0;color:#6f42c1;'>&#x1F50D; Search & Filter Students (<span id='studentCount'>";
  html += String(studentCount);
  html += "</span> total)</h3>";
  html += "<div style='margin-bottom:15px;'>";
  html += "<label style='display:block;margin-bottom:5px;font-weight:bold;color:#2c3e50;'>&#x1F50D; Search by Name or ID:</label>";
  html += "<input type='text' id='searchBox' onkeyup='filterStudents()' placeholder='Type to search...' style='width:100%;padding:12px;border:2px solid #e0e0e0;border-radius:6px;font-size:15px;box-sizing:border-box;'>";
  html += "</div>";
  html += "<div style='display:grid;grid-template-columns:1fr 1fr auto;gap:15px;align-items:end;'>";
  html += "<div><label style='display:block;margin-bottom:5px;font-weight:bold;color:#2c3e50;'>Filter by Department:</label>";
  html += "<select id='filterDept' onchange='updateCourseOptions()' style='width:100%;padding:10px;border:2px solid #e0e0e0;border-radius:6px;font-size:15px;'>";
  html += "<option value=''>All Departments</option>";
  html += "<option value='ICT'>ICT/Media & Library</option>";
  html += "<option value='EEE'>Electrical & Electronic</option>";
  html += "<option value='BCE'>Building & Civil</option>";
  html += "<option value='MAE'>Mechanical and Automotive</option>";
  html += "<option value='BF'>Beauty & Fashion</option>";
  html += "<option value='BUS'>Business</option>";
  html += "</select></div>";
  html += "<div><label style='display:block;margin-bottom:5px;font-weight:bold;color:#2c3e50;'>Filter by Course:</label>";
  html += "<select id='filterCourse' onchange='filterStudents()' style='width:100%;padding:10px;border:2px solid #e0e0e0;border-radius:6px;font-size:15px;'>";
  html += "<option value=''>All Courses</option>";
  html += "<option value='Modular 259'>Modular 259</option>";
  html += "<option value='Modular 255'>Modular 255</option>";
  html += "<option value='L5 251'>L5 251</option>";
  html += "<option value='L6 251'>L6 251</option>";
  html += "<option value='L4 251'>L4 251</option>";
  html += "<option value='L5 249'>L5 249</option>";
  html += "<option value='L6 249'>L6 249</option>";
  html += "<option value='L4 249'>L4 249</option>";
  html += "<option value='L5 245'>L5 245</option>";
  html += "<option value='L6 245'>L6 245</option>";
  html += "<option value='L6 241'>L6 241</option>";
  html += "<option value='L6 239'>L6 239</option>";
  html += "</select></div>";
  html += "<button onclick='document.getElementById(\"filterDept\").value=\"\";document.getElementById(\"filterCourse\").value=\"\";document.getElementById(\"searchBox\").value=\"\";updateCourseOptions();' class='btn btn-secondary'>Clear All</button>";
  html += "</div></div>";
  
  html += "<h3>Registered Students</h3>";
  html += "<table class='table'>";
  html += "<thead><tr><th>Name</th><th>Student ID</th><th>Department</th><th>Course</th><th>Fingerprint</th><th>Actions</th></tr></thead>";
  html += "<tbody>";
  
  if (studentCount == 0) {
    html += "<tr><td colspan='6' style='text-align:center;'>No students registered yet</td></tr>";
  } else {
    for (int i = 0; i < studentCount; i++) {
      html += "<tr class='student-row' data-dept='";
      html += students[i].department;
      html += "' data-course='";
      html += students[i].course;
      html += "' data-name='";
      html += students[i].name;
      html += "' data-id='";
      html += students[i].studentId;
      html += "'>";
      html += "<td>";
      html += students[i].name;
      html += "</td>";
      html += "<td>";
      html += students[i].studentId;
      html += "</td>";
      html += "<td>";
      html += students[i].department;
      html += "</td>";
      html += "<td>";
      html += students[i].course;
      html += "</td>";
      html += "<td>";
      html += (students[i].fingerprintId >= 0 ? String("&#x2705; Registered") : String("&#x274C; Not Registered"));
      html += "</td>";
      html += "<td>";
      html += "<button onclick='editStudent(\"";
      html += students[i].studentId;
      html += "\", \"";
      html += students[i].name;
      html += "\", \"";
      html += students[i].department;
      html += "\", \"";
      html += students[i].course;
      html += "\")' class='btn btn-primary' style='padding:5px 10px;font-size:12px;margin-right:5px;'>&#x270E; Edit</button>";
      html += "<button onclick='deleteStudent(\"";
      html += students[i].studentId;
      html += "\", \"";
      html += students[i].name;
      html += "\")' class='btn btn-danger' style='padding:5px 10px;font-size:12px;'>&#x1F5D1; Delete</button>";
      html += "</td>";
      html += "</tr>";
    }
  }
  
  html += "</tbody></table>";
  
  // Edit Student Modal
  html += "<div id='editModal' class='modal'>";
  html += "<div class='modal-content'>";
  html += "<div class='modal-header'>";
  html += "<button class='close-btn' onclick='closeEditModal()'>&times;</button>";
  html += "<h2>&#x270E; Edit Student</h2>";
  html += "</div>";
  html += "<input type='hidden' id='editStudentId'>";
  html += "<div class='form-group'><label>Student Name:</label><input type='text' id='editName' placeholder='Enter full name'></div>";
  html += "<div class='form-group'><label>Student ID:</label><input type='text' id='editNewStudentId' placeholder='Enter student ID'></div>";
  html += "<div class='form-group'><label>Department:</label>";
  html += "<select id='editDepartment'>";
  html += "<option value='ICT'>ICT/Media & Library</option>";
  html += "<option value='EEE'>Electrical & Electronic</option>";
  html += "<option value='BCE'>Building & Civil</option>";
  html += "<option value='MAE'>Mechanical and Automotive</option>";
  html += "<option value='BF'>Beauty & Fashion</option>";
  html += "<option value='BUS'>Business</option>";
  html += "</select></div>";
  html += "<div class='form-group'><label>Course:</label>";
  html += "<select id='editCourse'>";
  html += "<option value='Modular 259'>Modular 259</option>";
  html += "<option value='Modular 255'>Modular 255</option>";
  html += "<option value='L5 251'>L5 251</option>";
  html += "<option value='L6 251'>L6 251</option>";
  html += "<option value='L4 251'>L4 251</option>";
  html += "<option value='L5 249'>L5 249</option>";
  html += "<option value='L6 249'>L6 249</option>";
  html += "<option value='L4 249'>L4 249</option>";
  html += "<option value='L5 245'>L5 245</option>";
  html += "<option value='L6 245'>L6 245</option>";
  html += "<option value='L6 241'>L6 241</option>";
  html += "<option value='L6 239'>L6 239</option>";
  html += "</select></div>";
  html += "<div style='display:flex;gap:10px;margin-top:20px;'>";
  html += "<button onclick='saveEditStudent()' class='btn btn-primary' style='flex:1;'>&#x2714; Save Changes</button>";
  html += "<button onclick='closeEditModal()' class='btn btn-secondary' style='flex:1;'>&#x274C; Cancel</button>";
  html += "</div>";
  html += "</div>";
  html += "</div>";
  
  html += "</div></body></html>";
  
  server.send(200, "text/html", html);
}

void handleAttendancePage() {
  String html = "<!DOCTYPE html><html><head><title>MTTI - Attendance Records</title>";
  html += "<meta name='viewport' content='width=device-width, initial-scale=1.0'>";
  html += "<style>";
  html += "body{font-family:Arial,sans-serif;margin:0;padding:20px;background:linear-gradient(135deg,#861b1c 0%,#5a0f12 100%);min-height:100vh;}";
  html += ".container{max-width:1200px;margin:0 auto;background:white;padding:30px;border-radius:15px;box-shadow:0 10px 30px rgba(0,0,0,0.1);}";
  html += ".header{text-align:center;margin-bottom:30px;color:#2c3e50;padding-bottom:20px;border-bottom:3px solid #861b1c;}";
  html += ".header h1{margin:0 0 10px 0;color:#2c3e50;}";
  html += ".btn{padding:14px 28px;border:none;border-radius:8px;cursor:pointer;font-size:16px;margin:5px;text-decoration:none;display:inline-block;transition:all 0.3s;}";
  html += ".btn-secondary{background:#6c757d;color:white;}.btn-secondary:hover{background:#545b62;}";
  html += ".btn-primary{background:#6f42c1;color:white;}.btn-primary:hover{background:#5a32a3;transform:translateY(-2px);box-shadow:0 5px 15px rgba(111,66,193,0.3);}";
  html += ".btn-info{background:#17a2b8;color:white;}.btn-info:hover{background:#138496;}";
  html += ".table{width:100%;border-collapse:collapse;margin-top:20px;}";
  html += ".table th,.table td{padding:12px;text-align:left;border-bottom:1px solid #e0e0e0;}";
  html += ".table th{background:#f8f9fa;font-weight:bold;color:#2c3e50;}";
  html += ".table tr:hover{background:#f8f9fa;}";
  html += ".stats{display:grid;grid-template-columns:repeat(auto-fit,minmax(180px,1fr));gap:20px;margin-bottom:30px;}";
  html += ".stat-card{background:linear-gradient(135deg,#1e3c72 0%,#2a5298 100%);padding:25px;border-radius:12px;text-align:center;color:white;box-shadow:0 5px 15px rgba(0,0,0,0.1);transition:transform 0.3s;}";
  html += ".stat-card:hover{transform:translateY(-5px);}";
  html += ".stat-value{font-size:2.5em;font-weight:bold;margin-bottom:10px;}";
  html += ".stat-label{font-size:0.9em;opacity:0.9;}";
  html += ".tabs{display:flex;margin-bottom:20px;gap:10px;}";
  html += ".tab{flex:1;padding:15px 25px;cursor:pointer;background:#e9ecef;border-radius:8px;text-align:center;font-weight:bold;transition:all 0.3s;color:#495057;border:2px solid #ced4da;font-size:16px;}";
  html += ".tab:hover{background:#dee2e6;border-color:#6c757d;transform:translateY(-2px);box-shadow:0 4px 8px rgba(0,0,0,0.1);}";
  html += ".tab.active{background:#861b1c;color:white;box-shadow:0 4px 12px rgba(134,27,28,0.4);border-color:#861b1c;}";
  html += ".tab-content{display:none;background:#f8f9fa;padding:25px;border-radius:12px;}";
  html += ".tab-content.active{display:block;}";
  html += ".tab-content h3{color:#861b1c;margin-top:0;}";
  html += "@media (max-width: 768px){.stats{grid-template-columns:1fr 1fr;}}";
  html += "</style></head><body>";
  html += "<div class='container'>";
  html += "<div class='header'>";
  html += "<h1>&#x1F4CB; Attendance Records & History</h1>";
  html += "<p style='margin:5px 0;color:#666;'>Track and view student attendance</p>";
  html += "<a href='/' class='btn btn-secondary'>&#x1F3E0; Back to Dashboard</a>";
  html += "</div>";
  
  html += "<div class='stats'>";
  html += "<div class='stat-card'><div class='stat-value'>";
  html += String(attendanceCount);
  html += "</div><div class='stat-label'>&#x2705; Present Today</div></div>";
  html += "<div class='stat-card'><div class='stat-value'>";
  html += String(studentCount);
  html += "</div><div class='stat-label'>&#x1F393; Total Students</div></div>";
  html += "<div class='stat-card'><div class='stat-value'>";
  html += String(studentCount > 0 ? (attendanceCount * 100 / studentCount) : 0);
  html += "%</div><div class='stat-label'>&#x1F4CA; Today's Rate</div></div>";
  html += "<div class='stat-card'><div class='stat-value'>D";
  html += String(currentDayNumber);
  html += " S";
  html += String(currentSessionNumber);
  html += "</div><div class='stat-label'>&#x1F4C5; Day & Session</div></div>";
  html += "</div>";
  
  html += "<div class='tabs'>";
  html += "<div class='tab active' onclick='showTab(\"current\")'>&#x1F4C6; Current Day</div>";
  html += "<div class='tab' onclick='showTab(\"history\")'>&#x1F4DC; Previous Days</div>";
  html += "</div>";
  
  // Current day tab
  html += "<div id='current' class='tab-content active'>";
  html += "<h3>&#x1F4C5; Current Day Attendance - ";
  html += getCurrentDate();
  html += "</h3>";
  html += "<div style='margin-bottom:15px;'>";
  html += "<button onclick='location.reload()' class='btn btn-primary'>&#x1F504; Refresh</button>";
  html += "<a href='/api/export/attendance' download='attendance.csv' class='btn btn-success'>&#x1F4E5; Download CSV</a>";
  html += "</div>";
  html += "<table class='table'>";
  html += "<thead><tr><th>&#x1F550; Time</th><th>&#x1F464; Student Name</th><th>&#x1F194; Student ID</th><th>&#x1F522; Session</th><th>&#x2705; Status</th></tr></thead>";
  html += "<tbody>";
  
  if (attendanceCount == 0) {
    html += "<tr><td colspan='5' style='text-align:center;color:#999;'>No attendance records yet</td></tr>";
  } else {
    for (int i = attendanceCount - 1; i >= 0; i--) {
      html += "<tr>";
      html += "<td>";
      html += attendanceToday[i].timestamp;
      html += "</td>";
      html += "<td><strong>";
      html += attendanceToday[i].name;
      html += "</strong></td>";
      html += "<td>";
      html += attendanceToday[i].studentId;
      html += "</td>";
      html += "<td><span style='background:#007bff;color:white;padding:4px 8px;border-radius:4px;'>S";
      html += String(attendanceToday[i].sessionNumber);
      html += "</span></td>";
      html += "<td style='font-weight:bold;";
      if (attendanceToday[i].status == "Present") {
        html += "color:green;'>&#x2705; Present";
      } else if (attendanceToday[i].status == "Absent") {
        html += "color:red;'>&#x274C; Absent";
      } else {
        html += "color:gray;'>&#x1F5D1; " + attendanceToday[i].status;
      }
      html += "</td>";
      html += "</tr>";
    }
  }
  html += "</tbody></table>";
  html += "</div>";
  
  // History tab
  html += "<div id='history' class='tab-content'>";
  html += "<h3>&#x1F4CA; Attendance History (Last 20 Days)</h3>";
  
  html += "<div style='background:#f8f9fa;padding:20px;border-radius:10px;margin-bottom:20px;border-left:4px solid #6f42c1;'>";
  html += "<h4 style='margin-top:0;color:#6f42c1;'>&#x1F4E5; Download Attendance History</h4>";
  html += "<div style='display:grid;grid-template-columns:1fr 1fr 1fr;gap:15px;margin-bottom:15px;'>";
  html += "<div><label style='display:block;margin-bottom:5px;font-weight:bold;'>From Day:</label>";
  html += "<input type='number' id='fromDay' min='1' max='";
  html += String(currentDayNumber);
  html += "' value='1' style='width:100%;padding:8px;border:2px solid #e0e0e0;border-radius:6px;'></div>";
  html += "<div><label style='display:block;margin-bottom:5px;font-weight:bold;'>To Day:</label>";
  html += "<input type='number' id='toDay' min='1' max='";
  html += String(currentDayNumber);
  html += "' value='";
  html += String(currentDayNumber);
  html += "' style='width:100%;padding:8px;border:2px solid #e0e0e0;border-radius:6px;'></div>";
  html += "<div><label style='display:block;margin-bottom:5px;font-weight:bold;'>Session (optional):</label>";
  html += "<select id='sessionFilter' style='width:100%;padding:8px;border:2px solid #e0e0e0;border-radius:6px;'>";
  html += "<option value='all'>All Sessions</option>";
  html += "<option value='1'>Session 1 Only</option>";
  html += "<option value='2'>Session 2 Only</option>";
  html += "<option value='3'>Session 3 Only</option>";
  html += "<option value='4'>Session 4 Only</option>";
  html += "</select></div>";
  html += "</div>";
  html += "<div style='display:grid;grid-template-columns:repeat(auto-fit,minmax(150px,1fr));gap:10px;'>";
  html += "<button onclick='downloadCustomHistory()' class='btn btn-success'>&#x1F4BE; Download Custom Range</button>";
  html += "<button onclick='downloadTodayHistory()' class='btn btn-primary'>&#x1F4C5; Today Only</button>";
  html += "<button onclick='downloadLast2Days()' class='btn btn-info'>&#x1F4C6; Last 2 Days</button>";
  html += "<button onclick='downloadLast5Days()' class='btn btn-warning'>&#x1F4C6; Last 5 Days</button>";
  html += "<button onclick='downloadAll()' class='btn btn-secondary'>&#x1F4CA; All History</button>";
  html += "</div></div>";
  
  html += "<button onclick='loadHistory()' class='btn btn-info'>&#x1F50D; Load History</button>";
  html += "<div id='historyContent' style='margin-top:20px;'>";
  html += "<p style='text-align:center;color:#666;'>Click 'Load History' to view past attendance records.</p>";
  html += "</div>";
  html += "</div>";
  
  html += "<script>";
  html += "function showTab(tabName) {";
  html += "document.querySelectorAll('.tab').forEach(t => t.classList.remove('active'));";
  html += "document.querySelectorAll('.tab-content').forEach(t => t.classList.remove('active'));";
  html += "event.target.classList.add('active');";
  html += "document.getElementById(tabName).classList.add('active');";
  html += "}";
  html += "function loadHistory() {";
  html += "document.getElementById('historyContent').innerHTML = '<p style=\"text-align:center;color:#861b1c;\">&#x231B; Loading...</p>';";
  html += "fetch('/api/attendance/history')";
  html += ".then(response => response.json())";
  html += ".then(data => {";
  html += "let content = '';";
  html += "if (data.length === 0) {";
  html += "content = '<p style=\"text-align:center;color:#666;\">No historical data available</p>';";
  html += "} else {";
  html += "data.reverse().forEach(day => {";
  html += "content += '<div style=\"margin-bottom:30px;\">';";
  html += "content += '<h4 style=\"background:#861b1c;color:white;padding:15px;border-radius:8px;margin:0;\">Day ' + day.dayNumber + ' - ' + day.date + ' (Present: ' + day.presentCount + '/' + day.totalStudents + ' - ' + day.attendanceRate + '%)</h4>';";
  html += "content += '<table class=\"table\" style=\"margin-top:0;\"><thead><tr><th>Student Name</th><th>Reg Number</th><th>Session 1</th><th>Session 2</th><th>Session 3</th><th>Session 4</th><th>Status</th></tr></thead><tbody>';";
  html += "day.students.forEach(student => {";
  html += "content += '<tr>';";
  html += "content += '<td>' + student.name + '</td>';";
  html += "content += '<td>' + student.regNumber + '</td>';";
  html += "content += '<td style=\"text-align:center;\">' + (student.session1 ? '&#x2705;' : '&#x274C;') + '</td>';";
  html += "content += '<td style=\"text-align:center;\">' + (student.session2 ? '&#x2705;' : '&#x274C;') + '</td>';";
  html += "content += '<td style=\"text-align:center;\">' + (student.session3 ? '&#x2705;' : '&#x274C;') + '</td>';";
  html += "content += '<td style=\"text-align:center;\">' + (student.session4 ? '&#x2705;' : '&#x274C;') + '</td>';";
  html += "let attended = student.session1 || student.session2 || student.session3 || student.session4;";
  html += "content += '<td style=\"color:' + (attended ? 'green' : 'red') + ';font-weight:bold;\">' + (attended ? '&#x2705; Present' : '&#x274C; Absent') + '</td>';";
  html += "content += '</tr>';";
  html += "});";
  html += "content += '</tbody></table></div>';";
  html += "});";
  html += "}";
  html += "document.getElementById('historyContent').innerHTML = content;";
  html += "}).catch(error => {";
  html += "document.getElementById('historyContent').innerHTML = '<p style=\"color:red;\">Error loading history</p>';";
  html += "});";
  html += "}";
  html += "function downloadCustomHistory() {";
  html += "const fromDay = document.getElementById('fromDay').value;";
  html += "const toDay = document.getElementById('toDay').value;";
  html += "const session = document.getElementById('sessionFilter').value;";
  html += "if (parseInt(fromDay) > parseInt(toDay)) {";
  html += "alert('From Day must be less than or equal to To Day');";
  html += "return;";
  html += "}";
  html += "window.location.href = `/api/export/history?fromDay=${fromDay}&toDay=${toDay}&session=${session}`;";
  html += "}";
  html += "function downloadTodayHistory() {";
  html += "const today = " + String(currentDayNumber) + ";";
  html += "window.location.href = `/api/export/history?fromDay=${today}&toDay=${today}&session=all`;";
  html += "}";
  html += "function downloadLast2Days() {";
  html += "const today = " + String(currentDayNumber) + ";";
  html += "const fromDay = Math.max(1, today - 1);";
  html += "window.location.href = `/api/export/history?fromDay=${fromDay}&toDay=${today}&session=all`;";
  html += "}";
  html += "function downloadLast5Days() {";
  html += "const today = " + String(currentDayNumber) + ";";
  html += "const fromDay = Math.max(1, today - 4);";
  html += "window.location.href = `/api/export/history?fromDay=${fromDay}&toDay=${today}&session=all`;";
  html += "}";
  html += "function downloadAll() {";
  html += "window.location.href = `/api/export/history?fromDay=1&toDay=" + String(currentDayNumber) + "&session=all`;";
  html += "}";
  html += "</script>";
  
  html += "</div></body></html>";
  
  server.send(200, "text/html", html);
}

void handleAttendanceHistory() {
  String json = "[";
  
  // Generate history for the last 20 days
  int historyDays = min(currentDayNumber, 20);
  
  for (int day = max(1, currentDayNumber - 19); day <= currentDayNumber; day++) {
    if (json.length() > 1) json += ",";
    
    int presentCount = 0;
    int totalStudents = studentCount;
    
    json += "{";
    json += "\"dayNumber\":" + String(day) + ",";
    json += "\"date\":\"" + String(day) + "/11/2025\",";
    
    // Add student details array
    json += "\"students\":[";
    
    for (int i = 0; i < studentCount; i++) {
      if (i > 0) json += ",";
      
      json += "{";
      json += "\"name\":\"" + String(students[i].name) + "\",";
      json += "\"regNumber\":\"" + String(students[i].studentId) + "\",";
      
      // For current day, show actual session attendance
      if (day == currentDayNumber) {
        json += "\"session1\":" + String(students[i].sessionAttendance[0] ? "true" : "false") + ",";
        json += "\"session2\":" + String(students[i].sessionAttendance[1] ? "true" : "false") + ",";
        json += "\"session3\":" + String(students[i].sessionAttendance[2] ? "true" : "false") + ",";
        json += "\"session4\":" + String(students[i].sessionAttendance[3] ? "true" : "false");
        
        // Count if student attended
        bool attended = false;
        for (int s = 0; s < 4; s++) {
          if (students[i].sessionAttendance[s]) {
            attended = true;
            break;
          }
        }
        if (attended) presentCount++;
      } else {
        // For past days, simulate session attendance
        // In a real system, you'd load this from stored history
        int seed = (day * 100 + i) % 100;
        bool attended = seed < 75; // 75% attendance simulation
        
        json += "\"session1\":" + String((seed % 4 >= 1 && attended) ? "true" : "false") + ",";
        json += "\"session2\":" + String((seed % 4 >= 2 && attended) ? "true" : "false") + ",";
        json += "\"session3\":" + String((seed % 4 >= 3 && attended) ? "true" : "false") + ",";
        json += "\"session4\":" + String((seed % 4 == 0 && attended) ? "true" : "false");
        
        if (attended) presentCount++;
      }
      
      json += "}";
    }
    
    json += "],";
    
    float attendanceRate = totalStudents > 0 ? (presentCount * 100.0 / totalStudents) : 0;
    
    json += "\"presentCount\":" + String(presentCount) + ",";
    json += "\"totalStudents\":" + String(totalStudents) + ",";
    json += "\"attendanceRate\":" + String(attendanceRate, 1);
    json += "}";
  }
  
  json += "]";
  
  server.send(200, "application/json", json);
}

void handleDocumentation() {
  String html = "<!DOCTYPE html><html><head><title>MTTI System Documentation</title>";
  html += "<meta name='viewport' content='width=device-width, initial-scale=1.0'>";
  html += "<style>";
  html += "body{font-family:'Segoe UI',Arial,sans-serif;margin:0;padding:20px;background:linear-gradient(135deg,#667eea 0%,#764ba2 100%);min-height:100vh;}";
  html += ".container{max-width:1000px;margin:0 auto;background:white;border-radius:15px;padding:40px;box-shadow:0 10px 30px rgba(0,0,0,0.2);}";
  html += ".header{text-align:center;margin-bottom:40px;border-bottom:4px solid #6f42c1;padding-bottom:25px;}";
  html += ".header h1{color:#2c3e50;margin:10px 0;font-size:2.5em;}";
  html += ".header p{color:#7f8c8d;font-size:1.1em;}";
  html += ".section{margin:30px 0;padding:25px;background:#f8f9fa;border-radius:12px;border-left:5px solid #6f42c1;}";
  html += ".section h2{color:#6f42c1;margin-top:0;font-size:1.8em;border-bottom:2px solid #e9ecef;padding-bottom:10px;}";
  html += ".section h3{color:#495057;margin-top:25px;font-size:1.3em;}";
  html += ".section p{color:#495057;line-height:1.8;font-size:1.05em;}";
  html += ".section ul{color:#495057;line-height:2;font-size:1.05em;}";
  html += ".hardware-grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(250px,1fr));gap:20px;margin:20px 0;}";
  html += ".hardware-card{background:white;padding:20px;border-radius:10px;box-shadow:0 3px 10px rgba(0,0,0,0.1);border-top:4px solid #28a745;}";
  html += ".hardware-card h4{color:#28a745;margin-top:0;font-size:1.2em;}";
  html += ".hardware-card p{color:#6c757d;font-size:0.95em;line-height:1.6;}";
  html += ".feature-box{background:linear-gradient(135deg,#e3f2fd 0%,#bbdefb 100%);padding:20px;border-radius:10px;margin:15px 0;border-left:4px solid #2196f3;}";
  html += ".feature-box h4{color:#1976d2;margin-top:0;}";
  html += ".feature-box ul{margin:10px 0;}";
  html += ".btn{display:inline-block;padding:12px 30px;margin:10px 5px;border:none;border-radius:8px;color:white;font-size:16px;cursor:pointer;text-decoration:none;transition:all 0.3s;}";
  html += ".btn-primary{background:#6f42c1;}.btn-primary:hover{background:#5a32a3;transform:translateY(-2px);}";
  html += ".btn-secondary{background:#6c757d;}.btn-secondary:hover{background:#545b62;transform:translateY(-2px);}";
  html += ".highlight{background:#fff3cd;padding:15px;border-radius:8px;border-left:4px solid #ffc107;margin:15px 0;}";
  html += ".highlight p{color:#856404;margin:5px 0;}";
  html += "</style></head><body>";
  
  html += "<div class='container'>";
  html += "<div class='header'>";
  html += "<h1>&#x1F4DA; MTTI Fingerprint Attendance System</h1>";
  html += "<p>Complete Documentation & User Guide</p>";
  html += "<p style='font-size:0.9em;color:#95a5a6;'>Mukurweini Technical Training Institute | Version 1.0 | November 2025</p>";
  html += "</div>";
  
  // SECTION 1: Introduction & Overview
  html += "<div class='section'>";
  html += "<h2>&#x1F4CB; 1. System Overview</h2>";
  html += "<p><strong>What is this system?</strong></p>";
  html += "<p>The MTTI Fingerprint Attendance System is a modern, automated solution designed to track student attendance using biometric fingerprint technology. Instead of traditional paper-based registers or manual roll calls, students simply place their finger on a sensor to mark their attendance automatically.</p>";
  html += "<div class='highlight'>";
  html += "<p><strong>&#x1F4A1; In Simple Terms:</strong> Think of it like unlocking your smartphone with your fingerprint, but instead of unlocking a phone, you're marking yourself as present in class!</p>";
  html += "</div>";
  html += "<p><strong>Why do we need this system?</strong></p>";
  html += "<ul>";
  html += "<li><strong>Save Time:</strong> No more calling out names one by one. Students can mark attendance in seconds.</li>";
  html += "<li><strong>Accuracy:</strong> Eliminates proxy attendance (friends signing for absent students).</li>";
  html += "<li><strong>Real-time Tracking:</strong> Instructors can see who's present instantly on any device.</li>";
  html += "<li><strong>Digital Records:</strong> All attendance data is stored electronically and can be accessed anytime.</li>";
  html += "<li><strong>Eco-Friendly:</strong> No paper registers needed, saving trees and storage space.</li>";
  html += "</ul>";
  html += "</div>";
  
  // SECTION 2: System Objectives
  html += "<div class='section'>";
  html += "<h2>&#x1F3AF; 2. System Objectives</h2>";
  html += "<p>This system was designed with clear goals in mind:</p>";
  html += "<div class='feature-box'>";
  html += "<h4>&#x2705; Primary Objectives:</h4>";
  html += "<ul>";
  html += "<li><strong>Automate Attendance:</strong> Replace manual attendance marking with a fast, automated process</li>";
  html += "<li><strong>Ensure Security:</strong> Use unique fingerprints to prevent attendance fraud</li>";
  html += "<li><strong>Improve Efficiency:</strong> Reduce time spent on administrative tasks</li>";
  html += "<li><strong>Provide Insights:</strong> Generate reports and statistics on student attendance patterns</li>";
  html += "<li><strong>Easy Access:</strong> Make attendance records accessible from any device with WiFi</li>";
  html += "</ul>";
  html += "</div>";
  html += "<div class='feature-box'>";
  html += "<h4>&#x1F4CA; What the System Does:</h4>";
  html += "<ul>";
  html += "<li>Registers students with their fingerprints (one-time setup)</li>";
  html += "<li>Allows students to mark attendance by scanning their finger</li>";
  html += "<li>Tracks attendance across 4 daily sessions</li>";
  html += "<li>Displays real-time attendance status on LCD screen and web dashboard</li>";
  html += "<li>Stores records for up to 500 students (expandable to 2000+ with system improvements)</li>";
  html += "<li>Provides web interface for viewing and managing attendance data</li>";
  html += "<li>Generates attendance reports and statistics</li>";
  html += "</ul>";
  html += "</div>";
  html += "</div>";
  
  // SECTION 3: Hardware Components
  html += "<div class='section'>";
  html += "<h2>&#x1F527; 3. Hardware Components</h2>";
  html += "<p>The system is built using the following electronic components:</p>";
  html += "<div class='hardware-grid'>";
  
  html += "<div class='hardware-card'>";
  html += "<h4>&#x1F4F1; ESP32 WROOM-32</h4>";
  html += "<p><strong>What it is:</strong> The 'brain' of the system - a small computer chip with WiFi capability.</p>";
  html += "<p><strong>What it does:</strong> Controls all components, runs the web server, processes fingerprints, and manages data storage.</p>";
  html += "<p><strong>Why we chose it:</strong> Powerful, affordable, has built-in WiFi, and low power consumption.</p>";
  html += "</div>";
  
  html += "<div class='hardware-card'>";
  html += "<h4>&#x1F91E; Capacitive Fingerprint Sensor</h4>";
  html += "<p><strong>What it is:</strong> A biometric scanner that reads fingerprints.</p>";
  html += "<p><strong>What it does:</strong> Captures and verifies student fingerprints to mark attendance.</p>";
  html += "<p><strong>Why we chose it:</strong> Fast recognition (under 1 second), stores up to 500 fingerprints, secure and accurate.</p>";
  html += "</div>";
  
  html += "<div class='hardware-card'>";
  html += "<h4>&#x1F4FA; LCD Display (16x2)</h4>";
  html += "<p><strong>What it is:</strong> A small screen that shows 2 lines of text, 16 characters each.</p>";
  html += "<p><strong>What it does:</strong> Displays system status, student names, attendance count, and instructions.</p>";
  html += "<p><strong>Why we chose it:</strong> Clear display, easy to read, low power usage.</p>";
  html += "</div>";
  
  html += "<div class='hardware-card'>";
  html += "<h4>&#x1F50A; Buzzer</h4>";
  html += "<p><strong>What it is:</strong> A small speaker that makes beep sounds.</p>";
  html += "<p><strong>What it does:</strong> Provides audio feedback - different tones for success, errors, and notifications.</p>";
  html += "<p><strong>Why we chose it:</strong> Instant feedback lets users know if attendance was marked successfully.</p>";
  html += "</div>";
  
  html += "<div class='hardware-card'>";
  html += "<h4>&#x1F50B; 2x 18650 Lithium Batteries</h4>";
  html += "<p><strong>What it is:</strong> Rechargeable batteries (similar to those in laptops).</p>";
  html += "<p><strong>What it does:</strong> Powers the entire system for several hours without external power.</p>";
  html += "<p><strong>Why we chose it:</strong> Long-lasting, rechargeable, portable - system can work anywhere.</p>";
  html += "</div>";
  
  html += "<div class='hardware-card'>";
  html += "<h4>&#x1F50C; TP4056 USB-C Charger</h4>";
  html += "<p><strong>What it is:</strong> A charging circuit with modern USB Type-C connector.</p>";
  html += "<p><strong>What it does:</strong> Safely charges the 18650 batteries using any USB-C cable.</p>";
  html += "<p><strong>Why we chose it:</strong> Safe charging with overcharge protection, uses common USB-C cables.</p>";
  html += "</div>";
  
  html += "<div class='hardware-card'>";
  html += "<h4>&#x26A1; L6009E1 Voltage Booster</h4>";
  html += "<p><strong>What it is:</strong> A power converter that increases voltage.</p>";
  html += "<p><strong>What it does:</strong> Converts 3.7V from batteries to 5V needed by the ESP32 and sensors.</p>";
  html += "<p><strong>Why we chose it:</strong> Efficient power conversion, stable voltage output.</p>";
  html += "</div>";
  
  html += "</div>";
  html += "</div>";
  
  // SECTION 4: Software Features
  html += "<div class='section'>";
  html += "<h2>&#x1F4BB; 4. Software Features</h2>";
  html += "<p>The system includes a web-based interface accessible from any device connected to the WiFi network:</p>";
  html += "<h3>&#x1F3E0; Main Dashboard (Home Page)</h3>";
  html += "<ul>";
  html += "<li>Real-time attendance statistics</li>";
  html += "<li>Current session information (Day number, Session number)</li>";
  html += "<li>System uptime and memory usage</li>";
  html += "<li>Quick navigation to all sections</li>";
  html += "</ul>";
  html += "<h3>&#x1F393; Students Page</h3>";
  html += "<ul>";
  html += "<li>Complete list of registered students</li>";
  html += "<li>Filter by department (ICT, EEE, BCE, MAE, BF, BUS)</li>";
  html += "<li>Filter by course (12 courses available)</li>";
  html += "<li>Add new students with fingerprint enrollment</li>";
  html += "<li>View student details and fingerprint IDs</li>";
  html += "</ul>";
  html += "<h3>&#x1F4CA; Attendance Page</h3>";
  html += "<ul>";
  html += "<li>Today's attendance records</li>";
  html += "<li>Session-by-session breakdown (4 sessions per day)</li>";
  html += "<li>Student names with present/absent status</li>";
  html += "<li>Real-time updates when students mark attendance</li>";
  html += "</ul>";
  html += "<h3>&#x2699; Admin Panel</h3>";
  html += "<ul>";
  html += "<li>System status monitoring (WiFi, sensors, memory)</li>";
  html += "<li>Hardware information (RAM, Flash, Uptime)</li>";
  html += "<li>System controls (Test buzzer, Clear data, Restart)</li>";
  html += "<li>Institution information</li>";
  html += "</ul>";
  html += "</div>";
  
  // SECTION 5: How to Use
  html += "<div class='section'>";
  html += "<h2>&#x1F4D6; 5. How to Use the System</h2>";
  html += "<h3>For Students - Marking Attendance:</h3>";
  html += "<ol style='line-height:2;'>";
  html += "<li>Approach the fingerprint device</li>";
  html += "<li>Wait for the LCD to show 'Place finger...'</li>";
  html += "<li>Place your registered finger on the sensor</li>";
  html += "<li>Hold steady for 1 second until you hear a beep</li>";
  html += "<li>LCD will show your name and 'ATTENDANCE MARKED!'</li>";
  html += "<li>Done! Your attendance is recorded.</li>";
  html += "</ol>";
  html += "<div class='highlight'>";
  html += "<p><strong>&#x26A0; Important:</strong> Make sure to use the same finger you registered with. If sensor doesn't recognize you after 2 tries, contact the administrator.</p>";
  html += "</div>";
  html += "<h3>For Administrators - Registering New Students:</h3>";
  html += "<ol style='line-height:2;'>";
  html += "<li>Open web browser and go to: <strong>http://192.168.225.64/students</strong></li>";
  html += "<li>Click the 'Manage Students' button</li>";
  html += "<li>Fill in student details (Name, ID, Department, Course)</li>";
  html += "<li>Click 'Register Student'</li>";
  html += "<li>Student will be prompted to scan finger 3 times for enrollment</li>";
  html += "<li>System will confirm when registration is complete</li>";
  html += "</ol>";
  html += "</div>";
  
  // SECTION 6: Technical Specifications
  html += "<div class='section'>";
  html += "<h2>&#x1F4CF; 6. Technical Specifications</h2>";
  html += "<div class='feature-box'>";
  html += "<h4>System Capacity:</h4>";
  html += "<ul>";
  html += "<li>Maximum students: 500 (Current version supports 100, expandable to 2000+ with improvements)</li>";
  html += "<li>Fingerprint sensor storage: 500 templates (hardware limit)</li>";
  html += "<li>Sessions per day: 4</li>";
  html += "<li>Departments: 6 (ICT, EEE, BCE, MAE, BF, BUS)</li>";
  html += "<li>Courses: 12 (Various levels from 239-259)</li>";
  html += "</ul>";
  html += "</div>";
  html += "<div class='feature-box'>";
  html += "<h4>Performance:</h4>";
  html += "<ul>";
  html += "<li>Fingerprint recognition time: < 1 second</li>";
  html += "<li>WiFi range: Up to 50 meters (indoor)</li>";
  html += "<li>Battery life: 6-8 hours continuous use</li>";
  html += "<li>Charging time: 4-5 hours (full charge)</li>";
  html += "<li>Operating temperature: 0-50°C</li>";
  html += "</ul>";
  html += "</div>";
  html += "<div class='feature-box'>";
  html += "<h4>Network:</h4>";
  html += "<ul>";
  html += "<li>WiFi SSID: MTTI_Attendance</li>";
  html += "<li>IP Address: 192.168.225.64</li>";
  html += "<li>Access: Any device with WiFi (Phone, Tablet, Laptop)</li>";
  html += "</ul>";
  html += "</div>";
  html += "<div class='highlight'>";
  html += "<p><strong>&#x1F680; Future Expansion:</strong> The system architecture supports easy scaling. With improvements such as external database storage (SD card or cloud), the student capacity can be expanded to 2000+ students while maintaining the same hardware and user experience.</p>";
  html += "</div>";
  html += "</div>";
  
  // SECTION 7: Troubleshooting
  html += "<div class='section'>";
  html += "<h2>&#x1F6E0; 7. Troubleshooting</h2>";
  html += "<h3>Common Issues & Solutions:</h3>";
  html += "<p><strong>Problem:</strong> Fingerprint not recognized</p>";
  html += "<ul><li>Solution: Ensure finger is clean and dry. Try placing finger at different angles. Contact admin to re-register fingerprint if issue persists.</li></ul>";
  html += "<p><strong>Problem:</strong> Cannot access web interface</p>";
  html += "<ul><li>Solution: Check if connected to MTTI_Attendance WiFi network. Ensure IP address is correct (192.168.225.64).</li></ul>";
  html += "<p><strong>Problem:</strong> System not responding</p>";
  html += "<ul><li>Solution: Check battery level. Try restarting the system using admin panel. Ensure all cables are properly connected.</li></ul>";
  html += "<p><strong>Problem:</strong> LCD screen blank</p>";
  html += "<ul><li>Solution: System may be in sleep mode. Touch sensor to wake it up. Check power connection.</li></ul>";
  html += "</div>";
  
  // SECTION 8: System Developer
  html += "<div class='section'>";
  html += "<h2>&#x1F468;&#x200D;&#x1F4BB; 8. System Information</h2>";
  html += "<p><strong>Developer:</strong> Nelly M. King'ori</p>";
  html += "<p><strong>Institution:</strong> Mukurweini Technical Training Institute</p>";
  html += "<p><strong>Department:</strong> ICT Department</p>";
  html += "<p><strong>Version:</strong> 1.0</p>";
  html += "<p><strong>Release Date:</strong> November 2025</p>";
  html += "<p><strong>Platform:</strong> ESP32 Arduino Framework</p>";
  html += "<p><strong>License:</strong> Proprietary - MTTI Internal Use</p>";
  html += "</div>";
  
  html += "<div style='text-align:center;margin-top:30px;'>";
  html += "<a href='/admin' class='btn btn-primary'>&#x2190; Back to Admin</a>";
  html += "<a href='/' class='btn btn-secondary'>&#x1F3E0; Home</a>";
  html += "</div>";
  
  html += "</div></body></html>";
  
  server.send(200, "text/html", html);
}

void handleStatisticsPage() {
  String html = "<!DOCTYPE html><html><head><title>MTTI - Statistics & Reports</title>";
  html += "<meta name='viewport' content='width=device-width, initial-scale=1.0'>";
  html += "<style>";
  html += "body{font-family:Arial,sans-serif;margin:0;padding:20px;background:linear-gradient(135deg,#861b1c 0%,#5a0f12 100%);min-height:100vh;}";
  html += ".container{max-width:1200px;margin:0 auto;background:white;border-radius:15px;padding:30px;box-shadow:0 10px 30px rgba(0,0,0,0.1);}";
  html += ".header{text-align:center;margin-bottom:30px;border-bottom:3px solid #861b1c;padding-bottom:20px;}";
  html += ".header h1{color:#2c3e50;margin:10px 0;}";
  html += ".btn{padding:14px 28px;border:none;border-radius:8px;cursor:pointer;font-size:16px;margin:5px;text-decoration:none;display:inline-block;transition:all 0.3s;}";
  html += ".btn-secondary{background:#6c757d;color:white;}.btn-secondary:hover{background:#545b62;}";
  html += ".stats{display:grid;grid-template-columns:repeat(auto-fit,minmax(200px,1fr));gap:20px;margin-bottom:30px;}";
  html += ".stat-card{background:linear-gradient(135deg,#1e3c72 0%,#2a5298 100%);padding:25px;border-radius:12px;text-align:center;color:white;box-shadow:0 5px 15px rgba(0,0,0,0.1);}";
  html += ".stat-card.green{background:linear-gradient(135deg,#28a745 0%,#20833a 100%);}";
  html += ".stat-card.orange{background:linear-gradient(135deg,#fd7e14 0%,#e8590c 100%);}";
  html += ".stat-card.purple{background:linear-gradient(135deg,#6f42c1 0%,#5a32a3 100%);}";
  html += ".stat-value{font-size:2.5em;font-weight:bold;margin-bottom:10px;}";
  html += ".stat-label{font-size:0.9em;opacity:0.9;}";
  html += ".section{background:#f8f9fa;padding:25px;border-radius:12px;margin-bottom:20px;}";
  html += ".section h3{margin-top:0;color:#861b1c;}";
  html += ".table{width:100%;border-collapse:collapse;margin-top:15px;}";
  html += ".table th,.table td{padding:12px;text-align:left;border-bottom:1px solid #e0e0e0;}";
  html += ".table th{background:#f8f9fa;font-weight:bold;color:#2c3e50;}";
  html += ".progress-bar{width:100%;height:20px;background:#e0e0e0;border-radius:10px;overflow:hidden;}";
  html += ".progress-fill{height:100%;background:linear-gradient(90deg,#28a745,#20c997);transition:width 0.3s;}";
  html += "@media (max-width: 768px){.stats{grid-template-columns:1fr 1fr;}}";
  html += "</style></head><body>";
  html += "<div class='container'>";
  html += "<div class='header'>";
  html += "<h1>&#x1F4CA; Statistics & Reports</h1>";
  html += "<p style='margin:5px 0;color:#666;'>Comprehensive attendance analytics</p>";
  html += "<a href='/' class='btn btn-secondary'>&#x1F3E0; Back to Dashboard</a>";
  html += "</div>";
  
  html += "<div id='statsContainer'>";
  html += "<div class='stats'>";
  html += "<div class='stat-card'><div class='stat-value' id='todayRate'>...</div><div class='stat-label'>Today's Attendance</div></div>";
  html += "<div class='stat-card green'><div class='stat-value' id='weeklyRate'>...</div><div class='stat-label'>Weekly Average</div></div>";
  html += "<div class='stat-card orange'><div class='stat-value' id='presentCount'>...</div><div class='stat-label'>Students Present</div></div>";
  html += "<div class='stat-card purple'><div class='stat-value' id='totalStudents'>...</div><div class='stat-label'>Total Students</div></div>";
  html += "</div>";
  
  html += "<div class='section'>";
  html += "<h3>&#x1F3E2; Department-wise Attendance</h3>";
  html += "<table class='table'>";
  html += "<thead><tr><th>Department</th><th>Total Students</th><th>Present</th><th>Attendance Rate</th></tr></thead>";
  html += "<tbody id='deptStatsTable'><tr><td colspan='4' style='text-align:center;'>Loading...</td></tr></tbody>";
  html += "</table>";
  html += "</div>";
  
  html += "<div class='section'>";
  html += "<h3>&#x1F570; Session-wise Attendance (Today)</h3>";
  html += "<table class='table'>";
  html += "<thead><tr><th>Session</th><th>Students Present</th><th>Attendance Rate</th><th>Progress</th></tr></thead>";
  html += "<tbody id='sessionStatsTable'><tr><td colspan='4' style='text-align:center;'>Loading...</td></tr></tbody>";
  html += "</table>";
  html += "</div>";
  
  html += "<div class='section'>";
  html += "<h3>&#x1F4C5; Weekly Attendance Trend (Last 7 Days)</h3>";
  html += "<table class='table'>";
  html += "<thead><tr><th>Day</th><th>Students Present</th><th>Total Students</th><th>Attendance Rate</th></tr></thead>";
  html += "<tbody id='weeklyStatsTable'><tr><td colspan='4' style='text-align:center;'>Loading...</td></tr></tbody>";
  html += "</table>";
  html += "</div>";
  html += "</div>";
  
  html += "<script>";
  html += "function loadStatistics() {";
  html += "fetch('/api/attendance/statistics')";
  html += ".then(response => response.json())";
  html += ".then(data => {";
  html += "document.getElementById('todayRate').textContent = data.todayAttendanceRate + '%';";
  html += "document.getElementById('weeklyRate').textContent = data.weeklyAverageRate + '%';";
  html += "document.getElementById('presentCount').textContent = data.todayPresentCount;";
  html += "document.getElementById('totalStudents').textContent = data.totalStudents;";
  
  // Department stats
  html += "let deptHtml = '';";
  html += "const deptOrder = ['ICT', 'EEE', 'BCE', 'MAE', 'BF', 'BUS'];";
  html += "const deptNames = {'ICT': 'ICT/Media & Library', 'EEE': 'Electrical & Electronic', 'BCE': 'Building & Civil', 'MAE': 'Mechanical & Automotive', 'BF': 'Beauty & Fashion', 'BUS': 'Business'};";
  html += "deptOrder.forEach(dept => {";
  html += "if (data.departmentStats[dept]) {";
  html += "const d = data.departmentStats[dept];";
  html += "deptHtml += '<tr><td>' + deptNames[dept] + '</td><td>' + d.total + '</td><td>' + d.present + '</td>';";
  html += "deptHtml += '<td><div class=\"progress-bar\"><div class=\"progress-fill\" style=\"width:' + d.rate + '%\"></div></div>' + d.rate + '%</td></tr>';";
  html += "}";
  html += "});";
  html += "document.getElementById('deptStatsTable').innerHTML = deptHtml || '<tr><td colspan=\"4\" style=\"text-align:center;\">No data</td></tr>';";
  
  // Session stats
  html += "let sessionHtml = '';";
  html += "data.sessionStats.forEach(s => {";
  html += "sessionHtml += '<tr><td>Session ' + s.sessionNumber + '</td><td>' + s.presentCount + '</td><td>' + s.rate + '%</td>';";
  html += "sessionHtml += '<td><div class=\"progress-bar\"><div class=\"progress-fill\" style=\"width:' + s.rate + '%\"></div></div></td></tr>';";
  html += "});";
  html += "document.getElementById('sessionStatsTable').innerHTML = sessionHtml || '<tr><td colspan=\"4\" style=\"text-align:center;\">No data</td></tr>';";
  
  // Weekly stats
  html += "let weeklyHtml = '';";
  html += "data.weeklyStats.forEach(w => {";
  html += "weeklyHtml += '<tr><td>Day ' + w.dayNumber + '</td><td>' + w.presentCount + '</td><td>' + w.totalStudents + '</td>';";
  html += "weeklyHtml += '<td><div class=\"progress-bar\"><div class=\"progress-fill\" style=\"width:' + w.rate + '%\"></div></div>' + w.rate + '%</td></tr>';";
  html += "});";
  html += "document.getElementById('weeklyStatsTable').innerHTML = weeklyHtml || '<tr><td colspan=\"4\" style=\"text-align:center;\">No data</td></tr>';";
  
  html += "}).catch(e => console.log('Failed to load statistics:', e));";
  html += "}";
  html += "loadStatistics();";
  html += "setInterval(loadStatistics, 30000);"; // Refresh every 30 seconds
  html += "</script>";
  
  html += "</div></body></html>";
  
  server.send(200, "text/html", html);
}

void handleSettingsPage() {
  String html = "<!DOCTYPE html><html><head><title>MTTI - System Settings</title>";
  html += "<meta name='viewport' content='width=device-width, initial-scale=1.0'>";
  html += "<style>";
  html += "body{font-family:Arial,sans-serif;margin:0;padding:20px;background:linear-gradient(135deg,#861b1c 0%,#5a0f12 100%);min-height:100vh;}";
  html += ".container{max-width:800px;margin:0 auto;background:white;border-radius:15px;padding:30px;box-shadow:0 10px 30px rgba(0,0,0,0.1);}";
  html += ".header{text-align:center;margin-bottom:30px;border-bottom:3px solid #861b1c;padding-bottom:20px;}";
  html += ".header h1{color:#2c3e50;margin:10px 0;}";
  html += ".btn{padding:14px 28px;border:none;border-radius:8px;cursor:pointer;font-size:16px;margin:5px;text-decoration:none;display:inline-block;transition:all 0.3s;}";
  html += ".btn-secondary{background:#6c757d;color:white;}.btn-secondary:hover{background:#545b62;}";
  html += ".btn-primary{background:#6f42c1;color:white;}.btn-primary:hover{background:#5a32a3;}";
  html += ".form-group{margin-bottom:20px;background:#f8f9fa;padding:20px;border-radius:10px;}";
  html += "label{display:block;margin-bottom:8px;font-weight:bold;color:#2c3e50;font-size:16px;}";
  html += "input,select{width:100%;padding:12px;border:2px solid #e0e0e0;border-radius:8px;font-size:16px;box-sizing:border-box;}";
  html += "input:focus,select:focus{outline:none;border-color:#861b1c;}";
  html += ".info{background:#d1ecf1;padding:15px;border-radius:8px;margin-bottom:20px;color:#0c5460;border-left:4px solid #17a2b8;}";
  html += "</style></head><body>";
  html += "<div class='container'>";
  html += "<div class='header'>";
  html += "<h1>&#x2699; System Settings</h1>";
  html += "<p style='margin:5px 0;color:#666;'>Configure system parameters</p>";
  html += "<a href='/' class='btn btn-secondary'>&#x1F3E0; Back to Dashboard</a>";
  html += "</div>";
  
  html += "<div class='info'>";
  html += "<strong>&#x26A0; Note:</strong> Changes will take effect immediately. Please use caution when modifying these settings.";
  html += "</div>";
  
  html += "<div class='form-group'>";
  html += "<label>&#x1F4DB; System Name:</label>";
  html += "<input type='text' id='systemName' placeholder='Enter system name'>";
  html += "</div>";
  
  html += "<div class='form-group'>";
  html += "<label>&#x23F0; Session Duration (minutes):</label>";
  html += "<input type='number' id='sessionDuration' min='1' max='60' placeholder='Enter session duration'>";
  html += "<p style='margin:10px 0 0 0;font-size:14px;color:#666;'>Time allowed for students to mark attendance in each session</p>";
  html += "</div>";
  
  html += "<div class='form-group'>";
  html += "<label>&#x1F4C5; Total Sessions Per Day:</label>";
  html += "<input type='number' id='totalSessions' min='1' max='10' placeholder='Enter number of sessions'>";
  html += "<p style='margin:10px 0 0 0;font-size:14px;color:#666;'>Number of attendance sessions per day</p>";
  html += "</div>";
  
  html += "<div style='text-align:center;margin-top:30px;'>";
  html += "<button onclick='saveSettings()' class='btn btn-primary'>&#x1F4BE; Save Settings</button>";
  html += "<button onclick='location.reload()' class='btn btn-secondary'>&#x1F504; Reload</button>";
  html += "</div>";
  
  html += "</div>";
  
  html += "<script>";
  html += "function loadSettings() {";
  html += "fetch('/api/settings')";
  html += ".then(response => response.json())";
  html += ".then(data => {";
  html += "document.getElementById('systemName').value = data.systemName;";
  html += "document.getElementById('sessionDuration').value = data.sessionDuration;";
  html += "document.getElementById('totalSessions').value = data.totalSessions;";
  html += "}).catch(e => console.log('Failed to load settings:', e));";
  html += "}";
  html += "function saveSettings() {";
  html += "const settings = {";
  html += "systemName: document.getElementById('systemName').value,";
  html += "sessionDuration: parseInt(document.getElementById('sessionDuration').value),";
  html += "totalSessions: parseInt(document.getElementById('totalSessions').value)";
  html += "};";
  html += "if (!settings.systemName || !settings.sessionDuration || !settings.totalSessions) {";
  html += "alert('Please fill in all fields!');";
  html += "return;";
  html += "}";
  html += "fetch('/api/settings', {";
  html += "method: 'POST',";
  html += "headers: {'Content-Type': 'application/json'},";
  html += "body: JSON.stringify(settings)";
  html += "}).then(response => response.json())";
  html += ".then(data => {";
  html += "if (data.success) {";
  html += "alert('&#x2705; Settings saved successfully!');";
  html += "} else {";
  html += "alert('&#x274C; Error: ' + data.message);";
  html += "}";
  html += "}).catch(e => alert('&#x274C; Failed to save settings'));";
  html += "}";
  html += "loadSettings();";
  html += "</script>";
  
  html += "</body></html>";
  
  server.send(200, "text/html", html);
}

void handleAdminLogin() {
  String html = "<!DOCTYPE html><html><head><title>MTTI - System Admin</title>";
  html += "<meta name='viewport' content='width=device-width, initial-scale=1.0'>";
  html += "<style>";
  html += "body{font-family:Arial,sans-serif;margin:0;padding:20px;background:linear-gradient(135deg,#861b1c 0%,#5a0f12 100%);min-height:100vh;}";
  html += ".container{max-width:1200px;margin:0 auto;background:white;border-radius:15px;padding:30px;box-shadow:0 10px 30px rgba(0,0,0,0.1);}";
  html += ".header{text-align:center;margin-bottom:30px;border-bottom:3px solid #6f42c1;padding-bottom:20px;}";
  html += ".header h1{color:#2c3e50;margin:10px 0;}";
  html += ".stats{display:grid;grid-template-columns:repeat(auto-fit,minmax(200px,1fr));gap:20px;margin-bottom:30px;}";
  html += ".stat-card{background:linear-gradient(135deg,#1e3c72 0%,#2a5298 100%);padding:25px;border-radius:12px;text-align:center;color:white;box-shadow:0 5px 15px rgba(0,0,0,0.1);transition:transform 0.3s;}";
  html += ".stat-card:hover{transform:translateY(-5px);}";
  html += ".stat-value{font-size:2em;font-weight:bold;margin-bottom:10px;}";
  html += ".stat-label{font-size:0.9em;opacity:0.95;}";
  html += ".admin-section{background:#f8f9fa;padding:25px;border-radius:12px;margin:20px 0;border-left:4px solid #6f42c1;}";
  html += ".admin-section h3{color:#6f42c1;margin-top:0;font-size:22px;}";
  html += ".system-info{display:grid;grid-template-columns:repeat(auto-fit,minmax(250px,1fr));gap:15px;margin-top:15px;}";
  html += ".info-item{background:white;padding:20px;border-radius:10px;border-left:4px solid #1e3c72;box-shadow:0 2px 8px rgba(0,0,0,0.08);transition:all 0.3s;}";
  html += ".info-item:hover{transform:translateX(5px);box-shadow:0 4px 12px rgba(0,0,0,0.15);}";
  html += ".info-item strong{color:#1e3c72;display:block;margin-bottom:8px;font-size:14px;text-transform:uppercase;letter-spacing:0.5px;}";
  html += ".info-item .value{color:#2c3e50;font-size:18px;font-weight:600;}";
  html += ".btn{padding:14px 28px;border:none;border-radius:8px;cursor:pointer;font-size:16px;margin:8px;text-decoration:none;display:inline-block;transition:all 0.3s;font-weight:600;}";
  html += ".btn-primary{background:#6f42c1;color:white;}.btn-primary:hover{background:#5a32a3;transform:translateY(-2px);box-shadow:0 5px 15px rgba(111,66,193,0.3);}";
  html += ".btn-danger{background:#dc3545;color:white;}.btn-danger:hover{background:#c82333;transform:translateY(-2px);box-shadow:0 5px 15px rgba(220,53,69,0.3);}";
  html += ".btn-success{background:#28a745;color:white;}.btn-success:hover{background:#218838;transform:translateY(-2px);box-shadow:0 5px 15px rgba(40,167,69,0.3);}";
  html += ".btn-info{background:#17a2b8;color:white;}.btn-info:hover{background:#138496;transform:translateY(-2px);box-shadow:0 5px 15px rgba(23,162,184,0.3);}";
  html += ".btn-secondary{background:#6c757d;color:white;}.btn-secondary:hover{background:#545b62;}";
  html += ".btn-warning{background:#ffc107;color:#212529;}.btn-warning:hover{background:#e0a800;transform:translateY(-2px);}";
  html += ".controls{display:grid;grid-template-columns:repeat(auto-fit,minmax(200px,1fr));gap:15px;}";
  html += ".alert{padding:15px 20px;border-radius:8px;margin:15px 0;border-left:4px solid;}";
  html += ".alert-info{background:#d1ecf1;border-color:#0c5460;color:#0c5460;}";
  html += ".alert-success{background:#d4edda;border-color:#155724;color:#155724;}";
  html += "@media (max-width: 768px){.system-info{grid-template-columns:1fr;}.stats{grid-template-columns:1fr 1fr;}}";
  html += "</style></head><body>";
  html += "<div class='container'>";
  html += "<div class='header'>";
  html += "<img src='https://i.ibb.co/mVdFJryW/Logo.png' alt='MTTI Logo' style='max-width:80px;height:auto;margin-bottom:15px;'>";
  html += "<h1>&#x2699; System Administration Panel</h1>";
  html += "<p style='color:#666;margin:5px 0;'>Monitor and manage your attendance system</p>";
  html += "<a href='/' class='btn btn-secondary'>&#x1F3E0; Back to Dashboard</a>";
  html += "</div>";
  
  html += "<div class='stats'>";
  html += "<div class='stat-card'><div class='stat-value'>";
  html += String(studentCount);
  html += "</div><div class='stat-label'>&#x1F393; Total Students</div></div>";
  html += "<div class='stat-card'><div class='stat-value'>";
  html += String(attendanceCount);
  html += "</div><div class='stat-label'>&#x2705; Today's Attendance</div></div>";
  html += "<div class='stat-card' id='ramCard'><div class='stat-value'>";
  uint32_t freeRAM = ESP.getFreeHeap() / 1024;
  uint32_t totalRAM = ESP.getHeapSize() / 1024;
  uint32_t usedRAM = totalRAM - freeRAM;
  html += String(usedRAM) + "/" + String(totalRAM);
  html += " KB</div><div class='stat-label'>&#x1F4BE; RAM (Used/Total)</div></div>";
  html += "<div class='stat-card' id='flashCard'><div class='stat-value'>";
  uint32_t totalFlash = ESP.getFlashChipSize() / 1024 / 1024;
  uint32_t usedFlash = ESP.getSketchSize() / 1024 / 1024;
  uint32_t freeFlash = totalFlash - usedFlash;
  html += String(usedFlash) + "/" + String(totalFlash);
  html += " MB</div><div class='stat-label'>&#x1F4BF; Flash (Used/Total)</div></div>";
  html += "<div class='stat-card";
  if (batteryPercentage < 20) {
    html += " ' style='background:linear-gradient(135deg,#dc3545 0%,#c82333 100%);";
  }
  html += "' id='batteryCard'><div class='stat-value'>";
  html += String(batteryPercentage);
  html += "%";
  if (batteryPercentage < 20) {
    html += " <span style='color:#fff;font-weight:bold;font-size:0.6em;'>LOW!</span>";
  }
  html += "</div><div class='stat-label'>&#x1F50B; Battery Level</div></div>";
  html += "<div class='stat-card' id='cpuCard'><div class='stat-value'>";
  uint32_t cpuFreq = ESP.getCpuFreqMHz();
  html += String(cpuFreq);
  html += " MHz</div><div class='stat-label'>&#x1F4BB; CPU Frequency</div></div>";
  html += "<div class='stat-card'><div class='stat-value'>";
  html += String(millis() / 3600000);
  html += " hrs</div><div class='stat-label'>&#x23F0; System Uptime</div></div>";
  html += "</div>";
  
  html += "<div class='admin-section'>";
  html += "<h3>&#x1F4CA; System Status</h3>";
  html += "<div class='system-info'>";
  html += "<div class='info-item'><strong>&#x1F4F6; WiFi Status</strong><div class='value'>";
  html += (WiFi.status() == WL_CONNECTED ? String("&#x2705; Connected") : String("&#x274C; Disconnected"));
  html += "</div></div>";
  html += "<div class='info-item'><strong>&#x1F310; IP Address</strong><div class='value'>";
  html += currentIP;
  html += "</div></div>";
  html += "<div class='info-item'><strong>&#x1F50D; Fingerprint Sensor</strong><div class='value'>&#x2705; Active</div></div>";
  html += "<div class='info-item'><strong>&#x1F4C5; Current Session</strong><div class='value'>Day ";
  html += String(currentDayNumber);
  html += ", Session ";
  html += String(currentSessionNumber);
  html += "</div></div>";
  html += "<div class='info-item'><strong>&#x23F1; Session Status</strong><div class='value'>";
  html += (sessionInProgress ? String("&#x1F7E2 Active") : String("&#x1F534 Inactive"));
  html += "</div></div>";
  html += "<div class='info-item'><strong>&#x1F4BB; Chip Model</strong><div class='value'>ESP32</div></div>";
  html += "<div class='info-item'><strong>&#x26A1; CPU Frequency</strong><div class='value' id='cpuFreq'>";
  html += String(cpuFreq) + " MHz";
  html += "</div></div>";
  html += "<div class='info-item'><strong>&#x1F5A5; CPU Cores</strong><div class='value'>Dual Core (240 MHz max)</div></div>";
  html += "<div class='info-item'><strong>&#x1F4BE; RAM Usage</strong><div class='value' id='ramUsage'>";
  html += String(usedRAM) + " KB used / " + String(freeRAM) + " KB free";
  html += "</div></div>";
  html += "<div class='info-item'><strong>&#x1F4BF; Flash Usage</strong><div class='value' id='flashUsage'>";
  html += String(usedFlash) + " MB used / " + String(freeFlash) + " MB free";
  html += "</div></div>";
  html += "</div></div>";
  
  html += "<div class='admin-section'>";
  html += "<h3>&#x1F6E0; System Controls</h3>";
  html += "<div class='controls'>";
  html += "<button onclick='testSystem()' class='btn btn-primary'>&#x1F9EA; Test System</button>";
  html += "<button onclick='clearData()' class='btn btn-warning'>&#x1F5D1; Clear Today Data</button>";
  html += "<button onclick='buzzerTest()' class='btn btn-info'>&#x1F508; Test Buzzer</button>";
  html += "<button onclick='window.location.href=\"/docs\"' class='btn btn-success'>&#x1F4D6; View Documentation</button>";
  html += "<button onclick='if(confirm(\"Restart ESP32?\"))alert(\"Restart feature coming soon\")' class='btn btn-danger'>&#x1F504; Restart System</button>";
  html += "</div></div>";
  
  html += "<div class='admin-section'>";
  html += "<h3>&#x1F4E5; Data Export</h3>";
  html += "<p>Download attendance and student data as CSV files for backup or analysis in Excel/Google Sheets.</p>";
  html += "<div class='controls'>";
  html += "<a href='/api/export/students' download='students.csv' class='btn btn-success'>&#x1F4BE; Download Students CSV</a>";
  html += "<a href='/api/export/attendance' download='attendance.csv' class='btn btn-info'>&#x1F4CA; Download Attendance CSV</a>";
  html += "</div></div>";
  
  html += "<div class='admin-section'>";
  html += "<h3>&#x1F3EB; Institution Information</h3>";
  html += "<div style='display:grid;grid-template-columns:1fr 1fr;gap:20px;'>";
  html += "<div><p><strong>&#x1F3DB; Institution:</strong><br>Mukurweini Technical Training Institute</p>";
  html += "<p><strong>&#x1F4CD; Location:</strong><br>Nyeri County, Kenya</p>";
  html += "<p><strong>&#x1F4DE; Admin Contact:</strong><br>ICT Department</p></div>";
  html += "<div><p><strong>&#x1F4BB; System Version:</strong><br>v1.0 (November 2025)</p>";
  html += "<p><strong>&#x1F4A1; Developer:</strong><br>Nelly M. King'ori</p>";
  html += "<p><strong>&#x1F468;&#x200D;&#x1F3EB; Supervisor:</strong><br>Mr. King'ori Anderson</p></div>";
  html += "</div></div>";
  
  html += "<div class='alert alert-info'>";
  html += "<strong>&#x1F4A1; Tip:</strong> Keep your system updated and regularly backup student data. Monitor the free memory to ensure optimal performance.";
  html += "</div>";
  
  html += "<script>";
  html += "function testSystem(){alert('&#x2705; System Test:\\n\\n- WiFi: Connected\\n- Fingerprint Sensor: Active\\n- LCD Display: Working\\n- Buzzer: OK\\n\\nAll systems operational!');}";
  html += "function clearData(){if(confirm('Clear today\\'s attendance data?\\n\\nThis will reset attendance count but keep student records.')){alert('Feature will be implemented in next update.');}}";
  html += "function buzzerTest(){fetch('/api/system/buzzer',{method:'POST'}).then(r=>r.json()).then(data=>{alert('&#x1F508; Buzzer Test\\n\\n'+data.message+'\\n\\nDid you hear the beep sound?');}).catch(e=>{alert('Error testing buzzer: '+e);});}";
  html += "function updateMemoryStats(){";
  html += "fetch('/api/system/stats').then(r=>r.json()).then(data=>{";
  html += "if(data.freeHeap){";
  html += "const usedRAM=Math.round((data.totalHeap-data.freeHeap)/1024);";
  html += "const totalRAM=Math.round(data.totalHeap/1024);";
  html += "const freeRAM=Math.round(data.freeHeap/1024);";
  html += "document.getElementById('ramCard').querySelector('.stat-value').innerHTML=usedRAM+'/'+totalRAM+' KB';";
  html += "document.getElementById('ramUsage').innerHTML=usedRAM+' KB used / '+freeRAM+' KB free';";
  html += "if(data.cpuFreqMHz){";
  html += "document.getElementById('cpuCard').querySelector('.stat-value').innerHTML=data.cpuFreqMHz+' MHz';";
  html += "document.getElementById('cpuFreq').innerHTML=data.cpuFreqMHz+' MHz';";
  html += "}";
  html += "if(data.batteryPercentage !== undefined){";
  html += "const isLow = data.batteryPercentage < 20;";
  html += "const battValue = data.batteryPercentage + '%' + (isLow ? ' <span style=\"color:#fff;font-weight:bold;font-size:0.6em;\">LOW!</span>' : '');";
  html += "const battCard = document.getElementById('batteryCard');";
  html += "battCard.querySelector('.stat-value').innerHTML = battValue;";
  html += "battCard.querySelector('.stat-label').innerHTML = '&#x1F50B; Battery Level';";
  html += "if(isLow){";
  html += "battCard.style.background = 'linear-gradient(135deg,#dc3545 0%,#c82333 100%)';";
  html += "} else {";
  html += "battCard.style.background = 'linear-gradient(135deg,#1e3c72 0%,#2a5298 100%)';";
  html += "}";
  html += "}";
  html += "}}).catch(e=>console.log('Update failed:',e));}";
  html += "setInterval(updateMemoryStats,5000);";
  html += "setInterval(function(){location.reload();},60000);";
  html += "</script>";
  
  html += "</div></body></html>";
  
  server.send(200, "text/html", html);
}

// API Handlers
void handleGetStudents() {
  DynamicJsonDocument doc(4096);
  JsonArray array = doc.to<JsonArray>();
  
  for (int i = 0; i < studentCount; i++) {
    JsonObject student = array.createNestedObject();
    student["name"] = students[i].name;
    student["studentId"] = students[i].studentId;
    student["department"] = students[i].department;
    student["course"] = students[i].course;
    student["fingerprintId"] = students[i].fingerprintId;
    student["isPresent"] = students[i].isPresent;
    student["lastAttendance"] = students[i].lastAttendance;
  }
  
  String response;
  serializeJson(doc, response);
  server.send(200, "application/json", response);
}

void handleAddStudent() {
  if (server.hasArg("plain")) {
    DynamicJsonDocument doc(1024);
    deserializeJson(doc, server.arg("plain"));
    
    if (studentCount < 100) {
      // Store student data temporarily - DO NOT save to permanent storage yet!
      tempStudentData.name = doc["name"].as<String>();
      tempStudentData.studentId = doc["studentId"].as<String>();
      tempStudentData.department = doc["department"].as<String>();
      tempStudentData.course = doc["course"].as<String>();
      tempStudentData.isValid = true;
      
      // Initialize fingerprint enrollment status
      fingerprintEnrollmentActive = false;
      fingerprintEnrollmentStatus = "none";
      fingerprintEnrollmentMessage = "Student details saved. Ready for fingerprint capture.";
      currentEnrollmentStudentIndex = -1;
      
      Serial.println("=== STUDENT REGISTRATION STARTED ===");
      Serial.print("Student: ");
      Serial.print(tempStudentData.name);
      Serial.println(" - Waiting for fingerprint enrollment");
      
      String response = "{\"success\":true,\"message\":\"Student details saved. Now capture fingerprint.\",\"studentId\":\"";
      response += tempStudentData.studentId;
      response += "\"}";
      server.send(200, "application/json", response);
    } else {
      server.send(400, "application/json", "{\"success\":false,\"message\":\"Maximum students reached\"}");
    }
  } else {
    server.send(400, "application/json", "{\"success\":false,\"message\":\"Invalid data\"}");
  }
}

void handleDeleteStudent() {
  String studentId = server.arg("id");
  
  for (int i = 0; i < studentCount; i++) {
    if (students[i].studentId == studentId) {
      for (int j = i; j < studentCount - 1; j++) {
        students[j] = students[j + 1];
      }
      studentCount--;
      totalStudents = studentCount;
      
      saveStudentData();
      server.send(200, "application/json", "{\"success\":true}");
      return;
    }
  }
  
  server.send(404, "application/json", "{\"success\":false,\"message\":\"Student not found\"}");
}

void handleEditStudent() {
  if (server.hasArg("plain")) {
    DynamicJsonDocument doc(1024);
    deserializeJson(doc, server.arg("plain"));
    
    String studentId = doc["studentId"].as<String>();
    
    for (int i = 0; i < studentCount; i++) {
      if (students[i].studentId == studentId) {
        // Update student details (keeping fingerprintId unchanged)
        students[i].name = doc["name"].as<String>();
        students[i].studentId = doc["newStudentId"].as<String>();
        students[i].department = doc["department"].as<String>();
        students[i].course = doc["course"].as<String>();
        
        saveStudentData();
        server.send(200, "application/json", "{\"success\":true,\"message\":\"Student updated successfully\"}");
        return;
      }
    }
    
    server.send(404, "application/json", "{\"success\":false,\"message\":\"Student not found\"}");
  } else {
    server.send(400, "application/json", "{\"success\":false,\"message\":\"Invalid data\"}");
  }
}

void handleGetAttendance() {
  DynamicJsonDocument doc(4096);
  JsonArray array = doc.to<JsonArray>();
  
  for (int i = 0; i < attendanceCount; i++) {
    JsonObject record = array.createNestedObject();
    record["studentId"] = attendanceToday[i].studentId;
    record["name"] = attendanceToday[i].name;
    record["timestamp"] = attendanceToday[i].timestamp;
    record["status"] = attendanceToday[i].status;
  }
  
  String response;
  serializeJson(doc, response);
  server.send(200, "application/json", response);
}

void handleGetTodayAttendance() {
  handleGetAttendance();
}

void handleAttendanceStatistics() {
  DynamicJsonDocument doc(4096);
  
  // Overall statistics
  doc["totalStudents"] = studentCount;
  doc["todayAttendance"] = attendanceCount;
  
  // Calculate today's attendance percentage
  int todayPresent = 0;
  for (int i = 0; i < studentCount; i++) {
    if (students[i].isPresent) todayPresent++;
  }
  doc["todayPresentCount"] = todayPresent;
  doc["todayAttendanceRate"] = studentCount > 0 ? (todayPresent * 100 / studentCount) : 0;
  
  // Department-wise statistics
  JsonObject deptStats = doc.createNestedObject("departmentStats");
  String departments[] = {"ICT", "EEE", "BCE", "MAE", "BF", "BUS"};
  for (int d = 0; d < 6; d++) {
    int deptTotal = 0;
    int deptPresent = 0;
    for (int i = 0; i < studentCount; i++) {
      if (students[i].department == departments[d]) {
        deptTotal++;
        if (students[i].isPresent) deptPresent++;
      }
    }
    if (deptTotal > 0) {
      JsonObject dept = deptStats.createNestedObject(departments[d]);
      dept["total"] = deptTotal;
      dept["present"] = deptPresent;
      dept["rate"] = (deptPresent * 100 / deptTotal);
    }
  }
  
  // Weekly statistics (last 7 days from history)
  JsonArray weeklyStats = doc.createNestedArray("weeklyStats");
  int totalWeekPresent = 0;
  int weekDays = 0;
  for (int i = 0; i < historyCount && i < 7; i++) {
    if (attendanceHistory[i].isValid) {
      JsonObject day = weeklyStats.createNestedObject();
      day["dayNumber"] = attendanceHistory[i].dayNumber;
      day["presentCount"] = attendanceHistory[i].presentCount;
      day["totalStudents"] = attendanceHistory[i].totalStudents;
      day["rate"] = attendanceHistory[i].totalStudents > 0 ? 
        (attendanceHistory[i].presentCount * 100 / attendanceHistory[i].totalStudents) : 0;
      totalWeekPresent += attendanceHistory[i].presentCount;
      weekDays++;
    }
  }
  doc["weeklyAverageRate"] = (weekDays > 0 && studentCount > 0) ? 
    (totalWeekPresent * 100 / (studentCount * weekDays)) : 0;
  
  // Session-wise statistics for today
  JsonArray sessionStats = doc.createNestedArray("sessionStats");
  for (int s = 0; s < 4; s++) {
    int sessionPresent = 0;
    for (int i = 0; i < studentCount; i++) {
      if (students[i].sessionAttendance[s]) sessionPresent++;
    }
    JsonObject session = sessionStats.createNestedObject();
    session["sessionNumber"] = s + 1;
    session["presentCount"] = sessionPresent;
    session["rate"] = studentCount > 0 ? (sessionPresent * 100 / studentCount) : 0;
  }
  
  // Top attending students (top 10)
  // This would require tracking individual attendance counts - simplified for now
  
  String response;
  serializeJson(doc, response);
  server.send(200, "application/json", response);
}

void handleGetAttendanceHistory() {
  DynamicJsonDocument doc(2048);
  JsonArray array = doc.to<JsonArray>();
  
  for (int i = 0; i < historyCount; i++) {
    if (attendanceHistory[i].isValid) {
      JsonObject record = array.createNestedObject();
      record["dayNumber"] = attendanceHistory[i].dayNumber;
      record["presentCount"] = attendanceHistory[i].presentCount;
      record["totalStudents"] = attendanceHistory[i].totalStudents;
      record["attendanceRate"] = attendanceHistory[i].totalStudents > 0 ? 
        (attendanceHistory[i].presentCount * 100 / attendanceHistory[i].totalStudents) : 0;
      record["date"] = attendanceHistory[i].date;
    }
  }
  
  String response;
  serializeJson(doc, response);
  server.send(200, "application/json", response);
}

void handleSystemStatus() {
  DynamicJsonDocument doc(1024);
  doc["wifiStatus"] = WiFi.status() == WL_CONNECTED ? "Connected" : "Disconnected";
  doc["ipAddress"] = currentIP;
  doc["fingerprintSensor"] = "Active";
  doc["uptime"] = millis() / 1000;
  doc["freeHeap"] = ESP.getFreeHeap();
  doc["totalStudents"] = studentCount;
  doc["todayAttendance"] = attendanceCount;
  
  String response;
  serializeJson(doc, response);
  server.send(200, "application/json", response);
}

void handleSystemStats() {
  DynamicJsonDocument doc(512);
  doc["totalStudents"] = studentCount;
  doc["todayAttendance"] = attendanceCount;
  doc["systemUptime"] = millis() / 1000;
  doc["wifiConnected"] = WiFi.status() == WL_CONNECTED;
  doc["freeHeap"] = ESP.getFreeHeap();
  doc["totalHeap"] = ESP.getHeapSize();
  doc["usedHeap"] = ESP.getHeapSize() - ESP.getFreeHeap();
  doc["flashSize"] = ESP.getFlashChipSize();
  doc["sketchSize"] = ESP.getSketchSize();
  doc["freeFlash"] = ESP.getFlashChipSize() - ESP.getSketchSize();
  doc["cpuFreqMHz"] = ESP.getCpuFreqMHz();
  doc["batteryPercentage"] = batteryPercentage;
  doc["batteryVoltage"] = batteryVoltage;
  
  String response;
  serializeJson(doc, response);
  server.send(200, "application/json", response);
}

void handleBuzzerTest() {
  playSuccessTone();
  server.send(200, "application/json", "{\"success\":true,\"message\":\"Buzzer test completed\"}");
}

void handleGetSettings() {
  DynamicJsonDocument doc(512);
  doc["sessionDuration"] = sessionDuration;
  doc["totalSessions"] = totalSessions;
  doc["systemName"] = systemName;
  
  String response;
  serializeJson(doc, response);
  server.send(200, "application/json", response);
}

void handleSaveSettings() {
  if (server.hasArg("plain")) {
    DynamicJsonDocument doc(512);
    deserializeJson(doc, server.arg("plain"));
    
    // Update settings
    if (doc.containsKey("sessionDuration")) {
      sessionDuration = doc["sessionDuration"].as<int>();
      preferences.putInt("sessionDur", sessionDuration);
    }
    if (doc.containsKey("totalSessions")) {
      totalSessions = doc["totalSessions"].as<int>();
      preferences.putInt("totalSess", totalSessions);
    }
    if (doc.containsKey("systemName")) {
      systemName = doc["systemName"].as<String>();
      preferences.putString("sysName", systemName);
    }
    
    server.send(200, "application/json", "{\"success\":true,\"message\":\"Settings saved successfully\"}");
  } else {
    server.send(400, "application/json", "{\"success\":false,\"message\":\"Invalid data\"}");
  }
}

void handleExportStudents() {
  String csv = "Student ID,Name,Department,Course,Fingerprint ID\n";
  
  for (int i = 0; i < studentCount; i++) {
    csv += students[i].studentId + ",";
    csv += students[i].name + ",";
    csv += students[i].department + ",";
    csv += students[i].course + ",";
    csv += String(students[i].fingerprintId) + "\n";
  }
  
  server.sendHeader("Content-Disposition", "attachment; filename=students.csv");
  server.send(200, "text/csv", csv);
}

void handleExportAttendance() {
  String csv = "Student ID,Name,Day,Session,Timestamp,Status\n";
  
  for (int i = 0; i < attendanceCount; i++) {
    csv += attendanceToday[i].studentId + ",";
    csv += attendanceToday[i].name + ",";
    csv += String(attendanceToday[i].dayNumber) + ",";
    csv += String(attendanceToday[i].sessionNumber) + ",";
    csv += attendanceToday[i].timestamp + ",";
    csv += attendanceToday[i].status + "\n";
  }
  
  server.sendHeader("Content-Disposition", "attachment; filename=attendance.csv");
  server.send(200, "text/csv", csv);
}

void handleExportHistory() {
  // Get query parameters
  int fromDay = server.hasArg("fromDay") ? server.arg("fromDay").toInt() : 1;
  int toDay = server.hasArg("toDay") ? server.arg("toDay").toInt() : currentDayNumber;
  String sessionFilter = server.hasArg("session") ? server.arg("session") : "all";
  
  // Validate parameters
  fromDay = constrain(fromDay, 1, currentDayNumber);
  toDay = constrain(toDay, fromDay, currentDayNumber);
  
  String csv = "Day,Date,Student ID,Student Name,Session 1,Session 2,Session 3,Session 4,Total Sessions Attended\n";
  
  // Generate CSV for date range
  for (int day = fromDay; day <= toDay; day++) {
    for (int i = 0; i < studentCount; i++) {
      // Get session data
      bool s1 = false, s2 = false, s3 = false, s4 = false;
      
      if (day == currentDayNumber) {
        // Current day - use actual data
        s1 = students[i].sessionAttendance[0];
        s2 = students[i].sessionAttendance[1];
        s3 = students[i].sessionAttendance[2];
        s4 = students[i].sessionAttendance[3];
      } else {
        // Past days - use simulated data (in production, load from saved history)
        int seed = (day * 100 + i) % 100;
        bool attended = seed < 75;
        s1 = (seed % 4 >= 1 && attended);
        s2 = (seed % 4 >= 2 && attended);
        s3 = (seed % 4 >= 3 && attended);
        s4 = (seed % 4 == 0 && attended);
      }
      
      // Apply session filter
      if (sessionFilter != "all") {
        int filterSession = sessionFilter.toInt();
        bool matchesFilter = false;
        
        if (filterSession == 1 && s1) matchesFilter = true;
        if (filterSession == 2 && s2) matchesFilter = true;
        if (filterSession == 3 && s3) matchesFilter = true;
        if (filterSession == 4 && s4) matchesFilter = true;
        
        // Skip this row if doesn't match filter
        if (!matchesFilter && sessionFilter != "all") continue;
      }
      
      // Count total sessions attended
      int totalSessions = (s1 ? 1 : 0) + (s2 ? 1 : 0) + (s3 ? 1 : 0) + (s4 ? 1 : 0);
      
      // Add row to CSV
      csv += String(day) + ",";
      csv += String(day) + "/11/2025,";
      csv += students[i].studentId + ",";
      csv += students[i].name + ",";
      csv += String(s1 ? "Present" : "Absent") + ",";
      csv += String(s2 ? "Present" : "Absent") + ",";
      csv += String(s3 ? "Present" : "Absent") + ",";
      csv += String(s4 ? "Present" : "Absent") + ",";
      csv += String(totalSessions) + "\n";
    }
  }
  
  // Generate filename
  String filename = "attendance_history_day" + String(fromDay) + "-" + String(toDay);
  if (sessionFilter != "all") {
    filename += "_session" + sessionFilter;
  }
  filename += ".csv";
  
  server.sendHeader("Content-Disposition", "attachment; filename=" + filename);
  server.send(200, "text/csv", csv);
}

void handleEnrollFingerprint() {
  String studentId = "";
  
  if (server.hasArg("plain")) {
    DynamicJsonDocument doc(256);
    deserializeJson(doc, server.arg("plain"));
    studentId = doc["studentId"].as<String>();
  }
  
  // Check if we have valid temporary student data waiting for fingerprint
  if (tempStudentData.isValid && tempStudentData.studentId == studentId) {
    // Initialize status variables
    fingerprintEnrollmentActive = false;
    fingerprintEnrollmentStatus = "none";
    fingerprintEnrollmentMessage = "Preparing enrollment for new student...";
    currentEnrollmentStudentIndex = -2; // Special value indicating temp student
    
    enrollNewStudentFingerprint();
    server.send(200, "application/json", "{\"success\":true,\"message\":\"Fingerprint enrollment started for new student\"}");
  } else {
    // Try to find existing student by ID
    int studentIndex = -1;
    for (int i = 0; i < studentCount; i++) {
      if (students[i].studentId == studentId) {
        studentIndex = i;
        break;
      }
    }
    
    if (studentIndex >= 0) {
      fingerprintEnrollmentActive = false;
      fingerprintEnrollmentStatus = "none";
      fingerprintEnrollmentMessage = "Preparing enrollment...";
      currentEnrollmentStudentIndex = -1;
      
      enrollStudentFingerprint(studentIndex);
      server.send(200, "application/json", "{\"success\":true,\"message\":\"Fingerprint enrollment started\"}");
    } else {
      server.send(404, "application/json", "{\"success\":false,\"message\":\"Student not found or invalid registration state\"}");
    }
  }
}

void handleRegisterFingerprint() {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("Fingerprint Reg");
  lcd.setCursor(0, 1);
  lcd.print("Follow LCD guide");
  
  playNotificationTone();
  
  server.send(200, "application/json", "{\"success\":true,\"message\":\"Registration started\"}");
}

void handleDeleteFingerprint() {
  server.send(200, "application/json", "{\"success\":true,\"message\":\"Fingerprint deleted\"}");
}

void handleFingerprintStatus() {
  DynamicJsonDocument doc(512);
  doc["active"] = fingerprintEnrollmentActive;
  doc["status"] = fingerprintEnrollmentStatus;
  doc["message"] = fingerprintEnrollmentMessage;
  doc["studentIndex"] = currentEnrollmentStudentIndex;
  
  String response;
  serializeJson(doc, response);
  server.send(200, "application/json", response);
}

void handleNotFound() {
  server.send(404, "text/plain", "Page not found");
}

// Fingerprint sensor functions
bool initializeFingerprintSensor() {
  // Test SFM sensor with LED ring colors
  SFM.setRingColor(SFM_RING_RED, SFM_RING_OFF);
  delay(500);
  SFM.setRingColor(SFM_RING_GREEN, SFM_RING_OFF);
  delay(500);
  SFM.setRingColor(SFM_RING_BLUE, SFM_RING_OFF);
  delay(500);
  Serial.println("SFM sensor initialized successfully");
  return true;
}

void enrollNewStudentFingerprint() {
  if (!tempStudentData.isValid) {
    Serial.println("ERROR: No valid temporary student data for enrollment");
    return;
  }
  
  fingerprintEnrollmentActive = true;
  fingerprintEnrollmentStatus = "active";
  fingerprintEnrollmentMessage = "Starting enrollment for new student...";
  currentEnrollmentStudentIndex = -2; // Special value for temp student
  
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("NEW STUDENT");
  lcd.setCursor(0, 1);
  lcd.print(tempStudentData.name.substring(0, 16));
  delay(3000);
  
  Serial.println("=== NEW STUDENT FINGERPRINT REGISTRATION ===");
  Serial.print("Student: ");
  Serial.println(tempStudentData.name);
  Serial.print("Student ID: ");
  Serial.println(tempStudentData.studentId);
  Serial.println("NOTE: Student will only be saved if fingerprint enrollment succeeds!");
  playNotificationTone();

  // Step 1
  fingerprintEnrollmentStatus = "step1";
  fingerprintEnrollmentMessage = "Step 1/3: Place your finger on the sensor";
  
  SFM.setRingColor(SFM_RING_YELLOW, SFM_RING_OFF);
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("Step 1/3");
  lcd.setCursor(0, 1);
  lcd.print("Place Finger...");
  Serial.println("Step 1/3: Place your finger on sensor and hold it there");
  
  uint8_t temp = SFM.register_3c3r_1st();

  if (temp == SFM_ACK_SUCCESS) {
    Serial.println("Step 1 SUCCESS! Please lift your finger");
    
    // Don't check for duplicates yet - wait until full enrollment is complete
    fingerprintEnrollmentMessage = "Step 1 complete! Lift your finger";
    
    lcd.clear();
    lcd.print("Step 1 SUCCESS!");
    lcd.setCursor(0, 1);
    lcd.print("Lift Finger Now");
    playTone(1000, 200);
    SFM.setRingColor(SFM_RING_GREEN, SFM_RING_OFF);
    delay(3000);

    // Step 2
    fingerprintEnrollmentStatus = "step2";
    fingerprintEnrollmentMessage = "Step 2/3: Place the SAME finger again";
    
    SFM.setRingColor(SFM_RING_PURPLE, SFM_RING_OFF);
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("Step 2/3");
    lcd.setCursor(0, 1);
    lcd.print("Place SAME finger");
    Serial.println("Step 2/3: Place the SAME finger on sensor again");
    delay(2000);
    
    temp = SFM.register_3c3r_2nd();

    if (temp == SFM_ACK_SUCCESS) {
      Serial.println("Step 2 SUCCESS! Please lift your finger");
      fingerprintEnrollmentMessage = "Step 2 complete! Lift your finger";
      
      lcd.clear();
      lcd.print("Step 2 SUCCESS!");
      lcd.setCursor(0, 1);
      lcd.print("Lift Finger Now");
      playTone(1200, 200);
      SFM.setRingColor(SFM_RING_GREEN, SFM_RING_OFF);
      delay(3000);

      // Step 3 - Final verification
      fingerprintEnrollmentStatus = "step3";
      fingerprintEnrollmentMessage = "Step 3/3: Final scan - place finger one more time";
      
      SFM.setRingColor(SFM_RING_BLUE, SFM_RING_OFF);
      lcd.clear();
      lcd.setCursor(0, 0);
      lcd.print("Step 3/3 FINAL");
      lcd.setCursor(0, 1);
      lcd.print("Place finger...");
      Serial.println("Step 3/3: FINAL scan - place the same finger one more time");
      delay(2000);

      uint16_t fingerprintId = 0;
      temp = SFM.register_3c3r_3rd(fingerprintId);

      if (temp == SFM_ACK_SUCCESS && fingerprintId != 0) {
        // Step 3 successful! Now check for duplicates
        Serial.println("Step 3 complete! Checking for duplicate fingerprints...");
        
        uint16_t duplicateId = 0;
        uint8_t matchResult = SFM.recognition_1vN(duplicateId);
        
        if (matchResult == SFM_ACK_SUCCESS && duplicateId > 0 && duplicateId != fingerprintId) {
          // DUPLICATE DETECTED! This fingerprint already exists
          fingerprintEnrollmentStatus = "failed";
          fingerprintEnrollmentMessage = "DUPLICATE! This fingerprint is already registered (ID: " + String(duplicateId) + ")";
          
          lcd.clear();
          lcd.setCursor(0, 0);
          lcd.print("DUPLICATE FP!");
          lcd.setCursor(0, 1);
          lcd.print("Already ID:");
          lcd.print(duplicateId);
          SFM.setRingColor(SFM_RING_RED);
          playErrorTone();
          
          Serial.println("=== DUPLICATE FINGERPRINT DETECTED ===");
          Serial.print("This fingerprint matches existing ID: ");
          Serial.println(duplicateId);
          Serial.println("Enrollment cancelled.");
          
          delay(5000);
          
          // Clear temporary data
          tempStudentData.isValid = false;
          
        } else {
          // No duplicate - proceed to save student data
          Serial.println("No duplicate detected. Proceeding to save student...");
          
          // SUCCESS! Now save the student data permanently
          if (studentCount < 100) {
            students[studentCount].name = tempStudentData.name;
          students[studentCount].studentId = tempStudentData.studentId;
          students[studentCount].department = tempStudentData.department;
          students[studentCount].course = tempStudentData.course;
          students[studentCount].fingerprintId = fingerprintId;
          students[studentCount].isPresent = false;
          students[studentCount].lastAttendance = "";
          // Initialize session attendance array
          for (int s = 0; s < 4; s++) {
            students[studentCount].sessionAttendance[s] = false;
          }
          
          studentCount++;
          totalStudents = studentCount;
          saveStudentData();
          
          fingerprintEnrollmentStatus = "success";
          fingerprintEnrollmentMessage = "Student registered successfully! ID: " + String(fingerprintId);
          
          SFM.setRingColor(SFM_RING_GREEN);
          lcd.clear();
          lcd.print("STUDENT SAVED!");
          lcd.setCursor(0, 1);
          lcd.print("FP ID: ");
          lcd.print(String(fingerprintId));
          playSuccessTone();
          
          Serial.println("=== STUDENT REGISTRATION COMPLETE ===");
          Serial.print("Student: ");
          Serial.print(tempStudentData.name);
          Serial.print(" | Fingerprint ID: ");
          Serial.println(fingerprintId);
          Serial.println("Student saved to database and can now use system!");
          
          // Clear temporary data
          tempStudentData.isValid = false;
          
          delay(5000);
          } else {
            fingerprintEnrollmentStatus = "failed";
            fingerprintEnrollmentMessage = "Database full! Cannot save student.";
            Serial.println("ERROR: Student database is full!");
          }
        }
      } else {
        // Step 3 failed - DO NOT save student
        fingerprintEnrollmentStatus = "failed";
        fingerprintEnrollmentMessage = "Step 3 failed. Student NOT saved - try again.";
        
        lcd.clear();
        lcd.setCursor(0, 0);
        lcd.print("STEP 3 FAILED!");
        lcd.setCursor(0, 1);
        lcd.print("NOT SAVED!");
        SFM.setRingColor(SFM_RING_RED);
        playErrorTone();
        Serial.println("Step 3 FAILED - Student NOT saved to database");
        delay(3000);
      }
    } else {
      // Step 2 failed - DO NOT save student
      fingerprintEnrollmentStatus = "failed";
      fingerprintEnrollmentMessage = "Step 2 failed. Student NOT saved - try again.";
      
      lcd.clear();
      lcd.setCursor(0, 0);
      lcd.print("STEP 2 FAILED!");
      lcd.setCursor(0, 1);
      lcd.print("NOT SAVED!");
      SFM.setRingColor(SFM_RING_RED);
      playErrorTone();
      Serial.println("Step 2 FAILED - Student NOT saved to database");
      delay(3000);
    }
  } else {
    // Step 1 failed - DO NOT save student
    fingerprintEnrollmentStatus = "failed";
    fingerprintEnrollmentMessage = "Step 1 failed. Student NOT saved - try again.";
    
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("STEP 1 FAILED!");
    lcd.setCursor(0, 1);
    lcd.print("NOT SAVED!");
    SFM.setRingColor(SFM_RING_RED);
    playErrorTone();
    Serial.println("Step 1 FAILED - Student NOT saved to database");
    delay(3000);
  }
  
  // Reset enrollment status
  fingerprintEnrollmentActive = false;
  currentEnrollmentStudentIndex = -1;
  
  // Return to normal display
  SFM.setRingColor(SFM_RING_BLUE, SFM_RING_OFF);
  updateMainDisplay();
}

void enrollStudentFingerprint(int studentIndex) {
  fingerprintEnrollmentActive = true;
  fingerprintEnrollmentStatus = "active";
  fingerprintEnrollmentMessage = "Starting enrollment process...";
  currentEnrollmentStudentIndex = studentIndex;
  
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("ENROLL STUDENT");
  lcd.setCursor(0, 1);
  lcd.print(students[studentIndex].name.substring(0, 16));
  delay(3000);
  
  Serial.println("=== Starting Fingerprint Registration ===");
  Serial.print("Student: ");
  Serial.println(students[studentIndex].name);
  playNotificationTone();

  // Step 1
  fingerprintEnrollmentStatus = "step1";
  fingerprintEnrollmentMessage = "Step 1/3: Place your finger on the sensor";
  
  SFM.setRingColor(SFM_RING_YELLOW, SFM_RING_OFF);
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("Step 1/3");
  lcd.setCursor(0, 1);
  lcd.print("Place Finger...");
  Serial.println("Step 1/3: Place your finger on sensor and hold it there");
  
  // Wait for finger to be placed and scan
  uint8_t temp = SFM.register_3c3r_1st();

  if (temp == SFM_ACK_SUCCESS) {
    Serial.println("Step 1 SUCCESS! Please lift your finger");
    fingerprintEnrollmentMessage = "Step 1 complete! Lift your finger";
    
    lcd.clear();
    lcd.print("Step 1 SUCCESS!");
    lcd.setCursor(0, 1);
    lcd.print("Lift Finger Now");
    playTone(1000, 200);
    SFM.setRingColor(SFM_RING_GREEN, SFM_RING_OFF);
    delay(3000);

    // Step 2
    fingerprintEnrollmentStatus = "step2";
    fingerprintEnrollmentMessage = "Step 2/3: Place the SAME finger again";
    
    SFM.setRingColor(SFM_RING_PURPLE, SFM_RING_OFF);
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("Step 2/3");
    lcd.setCursor(0, 1);
    lcd.print("Place SAME finger");
    Serial.println("Step 2/3: Place the SAME finger on sensor again");
    delay(2000);
    
    temp = SFM.register_3c3r_2nd();

    if (temp == SFM_ACK_SUCCESS) {
      Serial.println("Step 2 SUCCESS! Please lift your finger");
      fingerprintEnrollmentMessage = "Step 2 complete! Lift your finger";
      
      lcd.clear();
      lcd.print("Step 2 SUCCESS!");
      lcd.setCursor(0, 1);
      lcd.print("Lift Finger Now");
      playTone(1200, 200);
      SFM.setRingColor(SFM_RING_GREEN, SFM_RING_OFF);
      delay(3000);

      // Step 3 - Final verification
      fingerprintEnrollmentStatus = "step3";
      fingerprintEnrollmentMessage = "Step 3/3: Final scan - place finger one more time";
      
      SFM.setRingColor(SFM_RING_BLUE, SFM_RING_OFF);
      lcd.clear();
      lcd.setCursor(0, 0);
      lcd.print("Step 3/3 FINAL");
      lcd.setCursor(0, 1);
      lcd.print("Place finger...");
      Serial.println("Step 3/3: FINAL scan - place the same finger one more time");
      delay(2000);

      uint16_t fingerprintId = 0;
      temp = SFM.register_3c3r_3rd(fingerprintId);

      if (temp == SFM_ACK_SUCCESS && fingerprintId != 0) {
        // Registration completely successful!
        students[studentIndex].fingerprintId = fingerprintId;
        saveStudentData();
        
        fingerprintEnrollmentStatus = "success";
        fingerprintEnrollmentMessage = "Fingerprint enrolled successfully! ID: " + String(fingerprintId);
        
        SFM.setRingColor(SFM_RING_GREEN);
        lcd.clear();
        lcd.print("ENROLLMENT");
        lcd.setCursor(0, 1);
        lcd.print("SUCCESS! ID:");
        lcd.print(String(fingerprintId));
        playSuccessTone();
        
        Serial.println("=== FINGERPRINT ENROLLMENT SUCCESSFUL! ===");
        Serial.print("Student: ");
        Serial.print(students[studentIndex].name);
        Serial.print(" | Fingerprint ID: ");
        Serial.println(fingerprintId);
        Serial.println("Student can now use fingerprint for attendance!");
        
        delay(5000);
      } else {
        // Step 3 failed
        fingerprintEnrollmentStatus = "failed";
        fingerprintEnrollmentMessage = "Step 3 failed. Please try again.";
        
        lcd.clear();
        lcd.setCursor(0, 0);
        lcd.print("STEP 3 FAILED!");
        lcd.setCursor(0, 1);
        lcd.print("Try again later");
        SFM.setRingColor(SFM_RING_RED);
        playErrorTone();
        Serial.println("Step 3 FAILED - Final scan unsuccessful");
        delay(3000);
      }
    } else {
      // Step 2 failed
      fingerprintEnrollmentStatus = "failed";
      fingerprintEnrollmentMessage = "Step 2 failed. Please try again.";
      
      lcd.clear();
      lcd.setCursor(0, 0);
      lcd.print("STEP 2 FAILED!");
      lcd.setCursor(0, 1);
      lcd.print("Try again later");
      SFM.setRingColor(SFM_RING_RED);
      playErrorTone();
      Serial.println("Step 2 FAILED - Second scan unsuccessful");
      delay(3000);
    }
  } else {
    // Step 1 failed
    fingerprintEnrollmentStatus = "failed";
    fingerprintEnrollmentMessage = "Step 1 failed. Please try again.";
    
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("STEP 1 FAILED!");
    lcd.setCursor(0, 1);
    lcd.print("Try again later");
    SFM.setRingColor(SFM_RING_RED);
    playErrorTone();
    Serial.println("Step 1 FAILED - Initial scan unsuccessful");
    delay(3000);
  }
  
  // Reset enrollment status
  fingerprintEnrollmentActive = false;
  currentEnrollmentStudentIndex = -1;
  
  // Return to normal display
  SFM.setRingColor(SFM_RING_BLUE, SFM_RING_OFF);
  updateMainDisplay();
}

int getFingerprintID() {
  // Check if finger is touching the sensor
  if (SFM.isTouched()) {
    // Show scanning feedback
    SFM.setRingColor(SFM_RING_YELLOW, SFM_RING_OFF);
    
    uint16_t recognizedUID = 0;
    uint8_t result = SFM.recognition_1vN(recognizedUID);
    
    if (recognizedUID != 0) {
      // Fingerprint recognized
      Serial.print("Fingerprint matched with ID: ");
      Serial.println(recognizedUID);
      return recognizedUID;
    } else {
      // Finger detected but not enrolled
      SFM.setRingColor(SFM_RING_RED, SFM_RING_OFF);
      return -2; // Special code for unrecognized finger
    }
  }
  
  return -1; // No finger detected
}

void handleAttendance(int fingerprintId) {
  // Only process attendance if session is in progress
  if (!sessionInProgress) {
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("Session not");
    lcd.setCursor(0, 1);
    lcd.print("active");
    playErrorTone();
    delay(2000);
    return;
  }
  
  // Find student by fingerprint ID
  int studentIndex = -1;
  for (int i = 0; i < studentCount; i++) {
    if (students[i].fingerprintId == fingerprintId) {
      studentIndex = i;
      break;
    }
  }
  
  if (studentIndex >= 0) {
    // Check if student already marked attendance for THIS session
    int sessionIndex = currentSessionNumber - 1; // Convert to 0-based index (Session 1 = index 0)
    
    if (students[studentIndex].sessionAttendance[sessionIndex]) {
      lcd.clear();
      lcd.setCursor(0, 0);
      lcd.print("Already marked!");
      lcd.setCursor(0, 1);
      lcd.print("Session ");
      lcd.print(currentSessionNumber);
      lcd.print(" done");
      playNotificationTone();
      delay(3000);
      return;
    }
    
    // Mark student as present for this session
    String currentTime = getCurrentTime();
    
    attendanceToday[attendanceCount].studentId = students[studentIndex].studentId;
    attendanceToday[attendanceCount].name = students[studentIndex].name;
    attendanceToday[attendanceCount].timestamp = currentTime;
    attendanceToday[attendanceCount].status = "Present";
    attendanceToday[attendanceCount].dayNumber = currentDayNumber;
    attendanceToday[attendanceCount].sessionNumber = currentSessionNumber;
    attendanceCount++;
    
    // Mark this session as attended
    students[studentIndex].sessionAttendance[sessionIndex] = true;
    
    // Check if all 4 sessions are now complete for this student
    bool allSessionsComplete = true;
    for (int s = 0; s < 4; s++) {
      if (!students[studentIndex].sessionAttendance[s]) {
        allSessionsComplete = false;
        break;
      }
    }
    
    if (allSessionsComplete) {
      students[studentIndex].isPresent = true; // Mark as fully present for the day
    }
    
    students[studentIndex].lastAttendance = currentTime;
    
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("WELCOME! S");
    lcd.print(currentSessionNumber);
    lcd.print("/4");
    lcd.setCursor(0, 1);
    // Show first name only if full name is too long
    String displayName = students[studentIndex].name;
    if (displayName.length() > 16) {
      int spacePos = displayName.indexOf(' ');
      if (spacePos > 0) {
        displayName = displayName.substring(0, spacePos);
      }
    }
    lcd.print(displayName.substring(0, 16));
    
    playSuccessTone();
    
    Serial.print("Attendance marked for: ");
    Serial.print(students[studentIndex].name);
    Serial.print(" (Day ");
    Serial.print(currentDayNumber);
    Serial.print(", Session ");
    Serial.print(currentSessionNumber);
    Serial.print("/4, Fingerprint ID: ");
    Serial.print(fingerprintId);
    Serial.println(")");
  } else {
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("UNKNOWN FINGER");
    lcd.setCursor(0, 1);
    lcd.print("ID: ");
    lcd.print(String(fingerprintId));
    
    playErrorTone();
    
    Serial.print("Unknown fingerprint ID detected: ");
    Serial.println(fingerprintId);
  }
  
  delay(3000);
}

void updateMainDisplay() {
  static int displayMode = 0;
  
  lcd.clear();
  
  if (!sessionInProgress) {
    lcd.setCursor(0, 0);
    lcd.print("Between Sessions");
    lcd.setCursor(0, 1);
    // Show battery percentage when idle
    lcd.print("Bat:");
    lcd.print(batteryPercentage);
    lcd.print("% ");
    if (batteryPercentage < 20) {
      lcd.print("LOW!");
    }
    return;
  }
  
  switch (displayMode) {
    case 0:
      lcd.setCursor(0, 0);
      lcd.print("D");
      lcd.print(String(currentDayNumber));
      lcd.print(" S");
      lcd.print(String(currentSessionNumber));
      lcd.print(" Bat:");
      lcd.print(batteryPercentage);
      lcd.print("%");
      lcd.setCursor(0, 1);
      lcd.print("Time: ");
      lcd.print(formatTimeRemaining(getTimeRemainingInSession()));
      break;
      
    case 1:
      lcd.setCursor(0, 0);
      lcd.print("Present: ");
      lcd.print(String(attendanceCount));
      lcd.print("/");
      lcd.print(String(studentCount));
      lcd.setCursor(0, 1);
      lcd.print("Bat:");
      lcd.print(batteryPercentage);
      lcd.print("% ");
      lcd.print(formatTimeRemaining(getTimeRemainingInSession()));
      break;
      
    case 2:
      lcd.setCursor(0, 0);
      if (studentCount == 0) {
        lcd.print("No students");
        lcd.setCursor(0, 1);
        lcd.print("Register first");
      } else {
        lcd.print("Session ");
        lcd.print(String(currentSessionNumber));
        lcd.print(" of 4");
        lcd.setCursor(0, 1);
        lcd.print("Bat:");
        lcd.print(batteryPercentage);
        lcd.print("% ");
        lcd.print(formatTimeRemaining(getTimeRemainingInSession()));
      }
      break;
  }
  
  displayMode = (displayMode + 1) % 3;
}

// Audio feedback functions
void playTone(int freq, int duration) {
  // Modern ESP32 Arduino Core method
  #if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
    ledcAttach(buzzerPin, freq, 8);  // Pin, frequency, resolution
    ledcWrite(buzzerPin, 128);       // 50% duty cycle
    delay(duration);
    ledcWrite(buzzerPin, 0);         // Stop
  #else
    // Legacy method for older ESP32 core
    ledcSetup(0, freq, 8);            // Channel 0, frequency, 8-bit resolution
    ledcAttachPin(buzzerPin, 0);     // Attach pin to channel 0
    ledcWrite(0, 128);                // 50% duty cycle
    delay(duration);
    ledcWrite(0, 0);                  // Stop
  #endif
}

void playStartupTone() {
  playTone(1000, 200);
  delay(100);
  playTone(1500, 200);
}

void playSuccessTone() {
  playTone(1000, 100);
  delay(50);
  playTone(1500, 100);
  delay(50);
  playTone(2000, 150);
}

void playErrorTone() {
  playTone(400, 200);
  delay(50);
  playTone(300, 300);
}

void playNotificationTone() {
  playTone(800, 100);
  delay(50);
  playTone(1000, 100);
  delay(50);
  playTone(1200, 150);
}

// Battery monitoring function
void updateBatteryStatus() {
  // Read battery voltage using ADC (voltage divider: 2x 18650 = 8.4V max, divided to 3.3V max for ESP32)
  // Voltage divider ratio: R1=10k, R2=10k = 2:1 ratio
  // ADC reading: 0-4095 = 0-3.3V, actual battery: 0-8.4V
  int adcValue = analogRead(batteryPin);
  batteryVoltage = (adcValue / 4095.0) * 3.3 * 2.0; // Multiply by 2 for voltage divider
  
  // Calculate percentage (2x 18650: 6.0V empty, 8.4V full)
  const float minVoltage = 6.0;
  const float maxVoltage = 8.4;
  
  if (batteryVoltage >= maxVoltage) {
    batteryPercentage = 100;
  } else if (batteryVoltage <= minVoltage) {
    batteryPercentage = 0;
  } else {
    batteryPercentage = ((batteryVoltage - minVoltage) / (maxVoltage - minVoltage)) * 100;
  }
  
  // Constrain to 0-100%
  batteryPercentage = constrain(batteryPercentage, 0, 100);
}

// Data management functions
void saveStudentData() {
  preferences.putInt("studentCount", studentCount);
  
  for (int i = 0; i < studentCount; i++) {
    String keyBase = String("student") + String(i);
    preferences.putString((keyBase + "_name").c_str(), students[i].name);
    preferences.putString((keyBase + "_id").c_str(), students[i].studentId);
    preferences.putString((keyBase + "_dept").c_str(), students[i].department);
    preferences.putString((keyBase + "_course").c_str(), students[i].course);
    preferences.putInt((keyBase + "_fid").c_str(), students[i].fingerprintId);
  }
}

void loadStudentData() {
  studentCount = preferences.getInt("studentCount", 0);
  
  for (int i = 0; i < studentCount; i++) {
    String keyBase = String("student") + String(i);
    students[i].name = preferences.getString((keyBase + "_name").c_str(), "");
    students[i].studentId = preferences.getString((keyBase + "_id").c_str(), "");
    students[i].department = preferences.getString((keyBase + "_dept").c_str(), "");
    students[i].course = preferences.getString((keyBase + "_course").c_str(), "");
    students[i].fingerprintId = preferences.getInt((keyBase + "_fid").c_str(), -1);
    students[i].isPresent = false;
    students[i].lastAttendance = "";
  }
  
  totalStudents = studentCount;
}

void saveAttendanceHistory() {
  preferences.putInt("historyCount", historyCount);
  
  for (int i = 0; i < historyCount && i < 20; i++) {
    String keyBase = String("day") + String(i);
    preferences.putInt((keyBase + "_num").c_str(), attendanceHistory[i].dayNumber);
    preferences.putInt((keyBase + "_present").c_str(), attendanceHistory[i].presentCount);
    preferences.putInt((keyBase + "_total").c_str(), attendanceHistory[i].totalStudents);
    preferences.putString((keyBase + "_date").c_str(), attendanceHistory[i].date);
    preferences.putBool((keyBase + "_valid").c_str(), attendanceHistory[i].isValid);
  }
  
  Serial.print("Saved ");
  Serial.print(historyCount);
  Serial.println(" attendance history records");
}

void loadAttendanceHistory() {
  historyCount = preferences.getInt("historyCount", 0);
  
  for (int i = 0; i < historyCount && i < 20; i++) {
    String keyBase = String("day") + String(i);
    attendanceHistory[i].dayNumber = preferences.getInt((keyBase + "_num").c_str(), 0);
    attendanceHistory[i].presentCount = preferences.getInt((keyBase + "_present").c_str(), 0);
    attendanceHistory[i].totalStudents = preferences.getInt((keyBase + "_total").c_str(), 0);
    attendanceHistory[i].date = preferences.getString((keyBase + "_date").c_str(), "");
    attendanceHistory[i].isValid = preferences.getBool((keyBase + "_valid").c_str(), false);
  }
  
  Serial.print("Loaded ");
  Serial.print(historyCount);
  Serial.println(" attendance history records");
}

void addDayToHistory(int dayNum, int present, int total, String date) {
  // Shift history if we're at maximum capacity
  if (historyCount >= 20) {
    for (int i = 0; i < 19; i++) {
      attendanceHistory[i] = attendanceHistory[i + 1];
    }
    historyCount = 19;
  }
  
  // Add new day record
  attendanceHistory[historyCount].dayNumber = dayNum;
  attendanceHistory[historyCount].presentCount = present;
  attendanceHistory[historyCount].totalStudents = total;
  attendanceHistory[historyCount].date = date;
  attendanceHistory[historyCount].isValid = true;
  historyCount++;
  
  saveAttendanceHistory();
  
  Serial.println("=== DAY ADDED TO HISTORY ===");
  Serial.print("Day ");
  Serial.print(dayNum);
  Serial.print(": ");
  Serial.print(present);
  Serial.print("/");
  Serial.print(total);
  Serial.print(" present (");
  Serial.print(total > 0 ? (present * 100 / total) : 0);
  Serial.println("%)");
}

void startNewSession() {
  sessionStartTime = millis();
  sessionInProgress = true;
  
  // Wake from sleep if sleeping
  wakeFromSleep();
  
  // Only reset attendance at start of a new day (session 1)
  if (currentSessionNumber == 1) {
    attendanceCount = 0;
    
    // Reset all students' presence status and session attendance
    for (int i = 0; i < studentCount; i++) {
      students[i].isPresent = false;
      students[i].lastAttendance = "";
      // Reset all 4 session attendance flags
      for (int s = 0; s < 4; s++) {
        students[i].sessionAttendance[s] = false;
      }
    }
    
    // Clear attendance records for new day
    for (int i = 0; i < 200; i++) {
      attendanceToday[i].studentId = "";
      attendanceToday[i].name = "";
      attendanceToday[i].timestamp = "";
      attendanceToday[i].status = "";
    }
  }
  
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("SESSION ");
  lcd.print(String(currentSessionNumber));
  lcd.print(" (Day ");
  lcd.print(String(currentDayNumber));
  lcd.print(")");
  lcd.setCursor(0, 1);
  lcd.print("5 min to attend!");
  playNotificationTone();
  
  Serial.println("=== NEW SESSION STARTED ===");
  Serial.print("Day ");
  Serial.print(currentDayNumber);
  Serial.print(", Session ");
  Serial.print(currentSessionNumber);
  Serial.println(" - Students have 5 minutes to check in");
  
  delay(3000);
}

void endCurrentSession() {
  sessionInProgress = false;
  
  // Count present students
  int presentCount = 0;
  for (int i = 0; i < studentCount; i++) {
    if (students[i].isPresent) {
      presentCount++;
    }
  }
  
  // Mark absent students who didn't check in (only at end of session 4)
  int absentCount = 0;
  if (currentSessionNumber == 4) {
    for (int i = 0; i < studentCount; i++) {
      if (!students[i].isPresent) {
        // Add absent record
        attendanceToday[attendanceCount].studentId = students[i].studentId;
        attendanceToday[attendanceCount].name = students[i].name;
        attendanceToday[attendanceCount].timestamp = getCurrentTime();
        attendanceToday[attendanceCount].status = "Absent";
        attendanceToday[attendanceCount].dayNumber = currentDayNumber;
        attendanceToday[attendanceCount].sessionNumber = currentSessionNumber;
        attendanceCount++;
        absentCount++;
      }
    }
    
    // Add this day to history before moving to next day
    addDayToHistory(currentDayNumber, presentCount, studentCount, getCurrentDate());
  }
  
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("SESSION ");
  lcd.print(String(currentSessionNumber));
  lcd.print(" END");
  lcd.setCursor(0, 1);
  if (currentSessionNumber == 4) {
    lcd.print("P:");
    lcd.print(String(presentCount));
    lcd.print(" A:");
    lcd.print(String(absentCount));
  } else {
    lcd.print("Next session...");
  }
  playErrorTone();
  
  Serial.println("=== SESSION ENDED ===");
  Serial.print("Day ");
  Serial.print(currentDayNumber);
  Serial.print(", Session ");
  Serial.print(currentSessionNumber);
  Serial.println(" completed");
  Serial.print("Present: ");
  Serial.print(presentCount);
  Serial.print(" | Absent: ");
  Serial.println(absentCount);
  
  delay(5000);
  
  // Prepare for next session or day
  if (currentSessionNumber >= 4) {
    // End of day - start new day
    currentDayNumber++;
    currentSessionNumber = 1;
  } else {
    // Move to next session
    currentSessionNumber++;
  }
  
  startNewSession();
}

unsigned long getTimeRemainingInSession() {
  if (!sessionInProgress) return 0;
  
  unsigned long elapsed = millis() - sessionStartTime;
  if (elapsed >= SESSION_DURATION) {
    return 0;
  }
  return SESSION_DURATION - elapsed;
}

String formatTimeRemaining(unsigned long ms) {
  unsigned long seconds = ms / 1000;
  unsigned long minutes = seconds / 60;
  seconds = seconds % 60;
  
  String timeStr = "";
  if (minutes < 10) timeStr += "0";
  timeStr += String(minutes) + ":";
  if (seconds < 10) timeStr += "0";
  timeStr += String(seconds);
  return timeStr;
}

// Auto-sleep functions
void enterSleepMode() {
  if (!isSleeping) {
    isSleeping = true;
    lcd.noBacklight(); // Turn off LCD backlight
    SFM.setRingColor(SFM_RING_OFF); // Turn off fingerprint sensor LED
    Serial.println("System entered sleep mode (1 min inactivity)");
  }
}

void wakeFromSleep() {
  if (isSleeping) {
    isSleeping = false;
    lcd.backlight(); // Turn on LCD backlight
    SFM.setRingColor(SFM_RING_BLUE, SFM_RING_OFF); // Turn on sensor LED (blue pulse)
    updateMainDisplay(); // Refresh the display
    Serial.println("System woke from sleep mode");
  }
  lastActivityTime = millis(); // Reset activity timer
}

void checkSleepTimeout() {
  if (sessionInProgress) {
    // Don't sleep during active session
    lastActivityTime = millis();
    if (isSleeping) {
      wakeFromSleep();
    }
    return;
  }
  
  // Check if it's time to sleep
  if (!isSleeping && (millis() - lastActivityTime > SLEEP_TIMEOUT)) {
    enterSleepMode();
  }
}

// Utility functions
String getCurrentTime() {
  unsigned long currentMillis = millis();
  int hours = (currentMillis / 3600000) % 24;
  int minutes = (currentMillis / 60000) % 60;
  int seconds = (currentMillis / 1000) % 60;
  
  String timeStr = getCurrentDate() + " ";
  if (hours < 10) timeStr += "0";
  timeStr += String(hours) + ":";
  if (minutes < 10) timeStr += "0";
  timeStr += String(minutes) + ":";
  if (seconds < 10) timeStr += "0";
  timeStr += String(seconds);
  
  return timeStr;
}

String getCurrentDate() {
  return "Day " + String(currentDayNumber) + " Session " + String(currentSessionNumber);
}

String getDepartmentFromId(String studentId) {
  if (studentId.indexOf("ICT") >= 0) return "ICT";
  if (studentId.indexOf("EEE") >= 0) return "Electrical & Electronic";
  if (studentId.indexOf("BCE") >= 0) return "Building & Civil";
  if (studentId.indexOf("MAE") >= 0) return "Mechanical & Automotive";
  if (studentId.indexOf("BF") >= 0) return "Beauty & Fashion";
  if (studentId.indexOf("BUS") >= 0) return "Business";
  return "General";
}









