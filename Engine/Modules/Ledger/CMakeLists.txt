# What changed in a generated world. Reads and writes files and nothing else,
# so a server without a screen can keep one.
bengine_library(Ledger EXCLUDE_FROM_ALL Ledger.cpp Region.cpp)
target_link_libraries(bEngineLedger PUBLIC bEngine::Files PRIVATE Threads::Threads)
