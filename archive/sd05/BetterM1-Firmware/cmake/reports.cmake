set(ENV{LC_ALL} C)
execute_process(COMMAND "${OBJDUMP}" -h -s -d "${ELF}"
  OUTPUT_FILE MAIN.lst COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${NM}" -n --defined-only "${ELF}"
  OUTPUT_FILE MAIN.sym COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${READELF}" -W -h -l -S -A "${ELF}"
  OUTPUT_FILE MAIN.readelf.txt COMMAND_ERROR_IS_FATAL ANY)
