// WLED boards on the network and whether they receive the sync. A low-priority task finds boards by mDNS
// (_wled._tcp) every 5 min and reads their /json/info every 30 s; it never writes to them.
#pragma once
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "settings.h"
#include "wled_info.h"

struct Receiver {
  std::string name;
  std::string ip;
  RxStatus status;
};

// settings (unicast targets) is read under lock; it must outlive the task.
void receivers_begin(const Settings& settings, std::mutex& lock);
void receivers_scan_now();  // mDNS search and poll as soon as possible
std::vector<Receiver> receivers_list(uint32_t* ageMs);  // ageMs: time since the last poll, or UINT32_MAX
void receivers_count(int* receiving, int* total);
