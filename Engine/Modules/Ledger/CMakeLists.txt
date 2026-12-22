# What changed in a generated world. Reads and writes files and nothing else,
# so a server without a screen can keep one.
find_package(Threads REQUIRED)
add_library(bEngineLedger STATIC EXCLUDE_FROM_ALL Ledger.cpp Region.cpp)
add_library(bEngine::Ledger ALIAS bEngineLedger)
target_link_libraries(bEngineLedger PUBLIC bEngine::Files PRIVATE Threads::Threads)
target_compile_features(bEngineLedger PUBLIC cxx_std_23)
bengine_target(bEngineLedger)
