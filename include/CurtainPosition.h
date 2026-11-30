
#pragma once

#include <string.h>

// 0%: đóng rèm, 90 độ
// 100%: mở rèm, 0 độ
inline bool curtainPercentValid(int percent) {
  return percent >= 0 && percent <= 100;
}

inline int curtainAngle(int percent) {
  return (9000 - percent * 90 + 50) / 100;
}

inline const char* curtainStatus(int percent) {
  if (percent == 0) return "CLOSED";
  if (percent == 100) return "OPEN";
  return "PARTIAL";
}

// OPEN, CLOSE, SET:n or compact {"position":n}; bare numbers are rejected.

inline int parseCurtainCommand(const char* command) {
  if (strcmp(command, "OPEN") == 0) return 100;
  if (strcmp(command, "CLOSE") == 0) return 0;

  // Dạng lệnh SET:50
  if (strncmp(command, "SET:", 4) == 0) {
    const char* digits = command + 4;
    if (*digits == '\0') return -1;

    int percent = 0;
    int count = 0;

    for (; *digits; ++digits) {
      if (*digits < '0' || *digits > '9' || ++count > 3)
        return -1;
      percent = percent * 10 + (*digits - '0');
    }

    return curtainPercentValid(percent) ? percent : -1;
  }

  // Dạng JSON: {"position":50}
  if (strncmp(command, "{\"POSITION\":", 12) == 0 ||
      strncmp(command, "{\"position\":", 12) == 0) {
    const char* digits = command + 12;
    if (*digits == '\0') return -1;

    int percent = 0;
    int count = 0;

    for (; *digits >= '0' && *digits <= '9'; ++digits) {
      if (++count > 3) return -1;
      percent = percent * 10 + (*digits - '0');
    }

    if (count == 0 || *digits != '}') return -1;
    if (*(digits + 1) != '\0') return -1;

    return curtainPercentValid(percent) ? percent : -1;
  }

  return -1;
}
