# cellscan: NoModem's receive-only LTE / 5G NR cell scanner (apps/cell_scan/main, see
# third_party/nomodem/UPSTREAM.txt), without its console app: scan.c, pss.c, sss.c, synth.c,
# sib1.c, nr.c, nr_scan.c. Only scan.c and scan.h are changed (scan_should_stop()).
set(nm ${CMAKE_CURRENT_LIST_DIR}/../../third_party/nomodem)
idf_component_register(SRCS "scan.c" "pss.c" "sss.c" "synth.c" "sib1.c" "nr.c" "nr_scan.c"
                       INCLUDE_DIRS "."
                       REQUIRES esp_sdr sdr_os lte_phy lte20 board_xtal esp_timer heap)
target_include_directories(${COMPONENT_LIB} PRIVATE ${nm}/components/common/lte_phy ${nm}/third_party/srsran/include)
set_source_files_properties(pss.c sss.c synth.c nr.c PROPERTIES COMPILE_OPTIONS "-O2;-ffast-math")
set_source_files_properties(pss.c PROPERTIES COMPILE_DEFINITIONS CS_REF_LEN=NR_PSS_LEN)
