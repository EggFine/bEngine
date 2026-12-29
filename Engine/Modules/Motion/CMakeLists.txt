# Character motion: clips, blending and matching. Pure pose logic on plain
# data: no renderer, physics or third-party dependency.
bengine_library(Motion EXCLUDE_FROM_ALL Motion.cpp Import.cpp Match.cpp Adjust.cpp)
