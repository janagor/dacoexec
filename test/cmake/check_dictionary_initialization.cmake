# Exercise the real frame driver. Value-initializing an enclosing payload
# can clear an entire dictionary before its lazy constructor even runs.
separate_arguments(flags NATIVE_COMMAND "${CXX_FLAGS}")
set(ir "${BUILD_DIR}/dictionary_step.ll")
execute_process(
  COMMAND "${CXX_COMPILER}" ${flags} -std=c++20 -O3 -DNDEBUG -fno-exceptions -S -emit-llvm "-I${SOURCE_DIR}/include"
          "${CMAKE_CURRENT_LIST_DIR}/dictionary_step.cpp" -o "${ir}" COMMAND_ERROR_IS_FATAL ANY)

file(STRINGS "${ir}" entries REGEX "^define .*advance_lz")
foreach(codec IN ITEMS lz78 lzw)
  if(NOT
     entries
     MATCHES
     "advance_${codec}")
    message(FATAL_ERROR "Missing ${codec} decoder step in ${ir}")
  endif()
endforeach()

# These decoders may clear small bookkeeping fields. A fixed-size bulk
# operation larger than a 4096-byte work slice cannot be a phrase copy.
file(STRINGS "${ir}" calls REGEX "call .*@llvm[.]mem(set|cpy|move)")
foreach(call IN LISTS calls)
  if(call MATCHES ", i(32|64) ([0-9]+), i1")
    if(CMAKE_MATCH_2 GREATER 4096)
      message(FATAL_ERROR "Dictionary-sized operation during a decoder step in ${ir}: ${call}")
    endif()
  endif()
endforeach()
