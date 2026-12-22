# Gera BuildInfo.h. A pasta audit/ não conta como alteração do código.
execute_process(COMMAND git rev-parse HEAD WORKING_DIRECTORY ${SOURCE_DIR}
  OUTPUT_VARIABLE COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE RC)
if(NOT RC EQUAL 0)
  set(COMMIT "desconhecido")
  set(DIRTY true)
else()
  execute_process(COMMAND git status --porcelain -- . ":(exclude)audit"
    WORKING_DIRECTORY ${SOURCE_DIR} OUTPUT_VARIABLE CHANGES)
  if(CHANGES STREQUAL "")
    set(DIRTY false)
  else()
    set(DIRTY true)
    message(STATUS "Código alterado em relação ao commit:\n${CHANGES}")
  endif()
endif()
file(CONFIGURE OUTPUT ${OUTPUT} CONTENT
"#pragma once
namespace viga::build {
inline constexpr const char* kVersion = \"@VERSION@\";
inline constexpr const char* kCommit = \"@COMMIT@\";
inline constexpr bool kDirty = @DIRTY@;
}
" @ONLY)
