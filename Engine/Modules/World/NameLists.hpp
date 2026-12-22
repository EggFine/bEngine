#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// The words names are made of, all in NameLists.cpp. Only Names.cpp reads it.
namespace be::world::lists {

const std::vector<std::string>& cities();    // Without the word for city, town or village.
const std::vector<std::string>& towns();
const std::vector<std::string>& villages();
const std::vector<std::string>& avenues();   // Arterials, without the word for street.
const std::vector<std::string>& streets();   // Local streets, and schools.
const std::vector<std::string>& quays();     // Streets along the water.
const std::vector<std::string>& surnames();
const std::vector<std::string>& temples();
const std::vector<std::string>& shopNames();
const std::vector<std::string>& trades();
const std::vector<std::string>& works();

// Where a slot of a pool of `size` lands when the pool is shuffled: different
// slots never land on the same word.
size_t shuffled(uint64_t seed, size_t slot, size_t size);

// 1 to 999 in Chinese: "四十七", "一百零三".
std::string numeral(int);

} // namespace be::world::lists
