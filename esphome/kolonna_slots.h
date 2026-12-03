#pragma once
// ============================================================
//  РОЛЬ ДАТЧИКА ПРИВЯЗАНА К АДРЕСУ, А НЕ К МЕСТУ НА ШИНЕ
// ============================================================
// Слот — это позиция на шине 1-Wire, а позиции ESPHome раздаёт по
// возрастанию адресов. Стоило добавить шестой датчик или заменить
// сгоревший — и порядок ехал: «куб» молча оказывался другим железом.
// Молча — потому что показания правдоподобные, разницу на глаз не видно.
//
// Это не косметика. По кубу висит автостоп на 98.5 °C (конец тела), по
// воде — авария охлаждения. Сработать они должны от своего датчика.
//
// Поэтому роль запоминает АДРЕС выбранного датчика (uint64 в NVS платы),
// а при каждом чтении ищет, на каком слоте этот адрес сейчас. Порядок
// поменялся — роль переехала за своим железом сама. Датчик исчез с шины —
// роль отдаёт «нет данных», а не показания соседа.
//
// Слоты остаются в интерфейсе как способ ВЫБРАТЬ датчик: адреса человеку
// ни о чём не говорят, а «зажми в кулаке и смотри, какой слот греется» —
// говорит. Выбрал слот — прошивка тут же запомнила его адрес.

#include "esphome/core/log.h"
#include "esphome/components/dallas_temp/dallas_temp.h"

#include <array>
#include <cstdlib>
#include <string>
#include <vector>
#include <cmath>

namespace kolonna_slots {

using Slot = esphome::dallas_temp::DallasTemperatureSensor;

/// Все слоты по порядку. Заполняется один раз на старте (on_boot), чтобы
/// не переписывать список из шести id в каждой лямбде. Пока пуст —
/// функции честно отвечают «не знаю», а не лезут в пустой вектор.
inline std::vector<Slot *> all;

/// «0x3b0000005209c928» → 0x3b0000005209c928
inline uint64_t parse(const std::string &s) {
  const char *p = s.c_str();
  if (s.size() > 2 && p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) p += 2;
  return (uint64_t) strtoull(p, nullptr, 16);
}

/// Адрес датчика, стоящего сейчас в этом слоте. Ноль — слота нет.
inline uint64_t addr_of(Slot *s) {
  return s ? parse(s->get_address_name()) : 0;
}

/// Номер слота (1..N) с этим адресом. 0 — роль не назначена,
/// -1 — назначена, но такого датчика на шине сейчас нет.
inline int slot_of(uint64_t want, const std::vector<Slot *> &slots) {
  if (!want) return 0;
  for (size_t i = 0; i < slots.size(); i++)
    if (addr_of(slots[i]) == want) return (int) i + 1;
  return -1;
}

/// Показание датчика с нужным адресом. NAN — не назначен или пропал.
inline float by_addr(uint64_t want, const std::vector<Slot *> &slots) {
  if (!want) return NAN;
  for (auto *s : slots)
    if (addr_of(s) == want) return s->state;
  return NAN;
}

/// Адрес датчика в слоте по его номеру из выпадающего списка
/// (0 = «нет», 1..N = слоты). Нужен в момент выбора роли.
inline uint64_t addr_by_index(size_t idx, const std::vector<Slot *> &slots) {
  if (idx == 0 || idx > slots.size()) return 0;
  return addr_of(slots[idx - 1]);
}

/// Что показать человеку про роль: куда она смотрит и жив ли датчик.
inline std::string status(uint64_t want, const std::vector<Slot *> &slots) {
  if (!want) return "не назначен";
  int n = slot_of(want, slots);
  char buf[64];
  if (n > 0) {
    snprintf(buf, sizeof(buf), "слот %d · 0x%016llx", n, (unsigned long long) want);
  } else {
    // Худший случай, и о нём надо знать прямо: датчик был назначен, а
    // сейчас его на шине нет — обрыв, отвалившаяся клемма, замена.
    snprintf(buf, sizeof(buf), "ПРОПАЛ 0x%016llx", (unsigned long long) want);
  }
  return std::string(buf);
}

/* Короткие формы для лямбд в YAML: список слотов берётся из all. */
inline int slot_of(uint64_t want)      { return slot_of(want, all); }
inline float by_addr(uint64_t want)    { return by_addr(want, all); }
inline uint64_t addr_by_index(size_t i){ return addr_by_index(i, all); }
inline std::string status(uint64_t want) { return status(want, all); }

// ============================================================
//  ПОПРАВКА ПРИНАДЛЕЖИТ ДАТЧИКУ, А НЕ РОЛИ (03.12.2026)
// ============================================================
// Раньше поправка (CAL) жила в роли: «Царга −0,26». Пока на роль всегда
// назначен один и тот же датчик — разницы нет. Но на сырце верх аппарата
// меряет другой датчик, и он получал чужие −0,26; переставил обратно —
// надо помнить вернуть. Человек, взявший плату себе, этого не знает вовсе.
//
// Теперь поправка лежит в таблице «адрес → поправка» и ездит с железом:
// откалибровал датчик один раз — в любой роли он показывает верно.
// В пульте поправка вводится в таблице СЛОТОВ (CAL Slot N): плата смотрит,
// какой датчик сейчас в слоте N, и пишет поправку на его адрес.
// Две параллельные таблицы, а не структура: globals ESPHome объявляются
// в main.cpp РАНЬШЕ, чем подключается этот файл, поэтому тип глобала
// обязан быть стандартным (std::array), своё имя там ещё не видно.
// Размер 12 — с запасом: 6 слотов + сменные датчики. Менять вместе с
// type: в globals (cal_addr / cal_val).
static const size_t CAL_N = 12;
using CalA = std::array<uint64_t, CAL_N>;
using CalV = std::array<float, CAL_N>;

/// Поправки, снятые 08.11.2026 по 78 °C (ACTION_PLAN_Автоматика.md).
/// Чужой плате не мешают: таких адресов у неё нет, строки просто лежат.
inline CalA cal_seed_addr() {
  return CalA{0x3b0000005209c928ULL, 0x520000060b00c928ULL,
              0x860000066f7ece28ULL, 0x5b0115911269ff28ULL};
}
inline CalV cal_seed_val() { return CalV{-0.40f, -0.26f, -0.60f, 1.12f}; }

/// Поправка датчика с этим адресом. Неизвестный датчик — 0.
inline float cal(const CalA &a, const CalV &v, uint64_t addr) {
  if (!addr) return 0.0f;
  for (size_t i = 0; i < CAL_N; i++)
    if (a[i] == addr) return v[i];
  return 0.0f;
}

/// Записать поправку датчику. Место ищется так: его же строка →
/// пустая → строка датчика, которого сейчас нет на шине (не убиваем
/// поправку живого). Всё занято живыми — некуда, false.
inline bool cal_set(CalA &a, CalV &v, uint64_t addr, float x) {
  if (!addr) return false;
  for (size_t i = 0; i < CAL_N; i++)
    if (a[i] == addr) { v[i] = x; return true; }
  if (x == 0.0f) return true;            // ноль и так по умолчанию
  for (size_t i = 0; i < CAL_N; i++)
    if (a[i] == 0) { a[i] = addr; v[i] = x; return true; }
  for (size_t i = 0; i < CAL_N; i++)
    if (slot_of(a[i]) < 0) { a[i] = addr; v[i] = x; return true; }
  ESP_LOGW("kolonna_slots", "таблица поправок полна, датчик 0x%016llx не записан",
           (unsigned long long) addr);
  return false;
}

/// Поправка датчика, стоящего сейчас в слоте n (1..6). NAN — слот пуст.
inline float cal_slot(const CalA &a, const CalV &v, size_t n) {
  uint64_t ad = addr_by_index(n);
  return ad ? cal(a, v, ad) : NAN;
}

/// Адреса всех слотов одной строкой «0x…;0x…;;» — пульту, чтобы
/// подписать, какой датчик в каком слоте и какая роль на нём.
inline std::string slot_addrs() {
  std::string s;
  char buf[24];
  for (size_t i = 0; i < all.size(); i++) {
    uint64_t a = addr_of(all[i]);
    if (a) { snprintf(buf, sizeof(buf), "0x%016llx", (unsigned long long) a); s += buf; }
    if (i + 1 < all.size()) s += ';';
  }
  return s;
}

}  // namespace kolonna_slots
