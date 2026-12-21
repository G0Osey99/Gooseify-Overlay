# goose_embed_fonts(<out.cpp>): a build step that turns assets/fonts into byte arrays
# (see core/ui/fonts_data.h). Shared by the DLL and the preview renderer (tools/preview).
set(GOOSE_ROOT "${CMAKE_CURRENT_LIST_DIR}/..")
function(goose_embed_fonts out)
  set(fonts
    ${GOOSE_ROOT}/assets/fonts/Inter-Medium.ttf
    ${GOOSE_ROOT}/assets/fonts/Inter-SemiBold.ttf
    ${GOOSE_ROOT}/assets/fonts/lucide.ttf)
  string(JOIN "|" files ${fonts})
  add_custom_command(
    OUTPUT ${out}
    COMMAND ${CMAKE_COMMAND} -DOUT=${out} -DFILES=${files} -DNAMES=kInterMedium|kInterSemiBold|kLucide
            -P ${GOOSE_ROOT}/cmake/embed.cmake
    DEPENDS ${fonts} ${GOOSE_ROOT}/cmake/embed.cmake
    COMMENT "Embedding fonts"
    VERBATIM)
endfunction()
