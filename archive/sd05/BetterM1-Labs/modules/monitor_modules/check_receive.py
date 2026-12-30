"""Exercise the offline C data slot with a pinned compact hello, no execution."""
import hashlib
import subprocess
from tempfile import TemporaryDirectory
from pathlib import Path
from check_modules import LAB, LOADER, HERE, SDK

import os
scratch = HERE.parents[1] / 'out/monitor-receive'
scratch.mkdir(parents=True, exist_ok=True)
os.environ.update(TEMP=str(scratch), TMP=str(scratch), TMPDIR=str(scratch))
with TemporaryDirectory(dir=scratch, ignore_cleanup_errors=True) as tmp:
    out = Path(tmp)
    env = dict(os.environ)
    subprocess.run(['arm-none-eabi-gcc', '-mcpu=arm926ej-s', '-marm', '-Os', '-Wall',
        '-Wextra', '-Werror', '-ffreestanding', '-nostdlib', '-Wl,--build-id=none,-z,max-page-size=256',
        '-I', LOADER, LAB/'module_entry.c', '-T', LAB/'module.ld', '-o', out/'hello.elf'], check=True, env=env)
    image = (out/'hello.elf').read_bytes()
    if hashlib.sha256(image).hexdigest() != '22ca6d0a791e5631100b733b99070578618bd9eba16a81b6b20f313535ad59d9':
        raise ValueError('unexpected compact fixture; check toolchain')
    (out/'fixture.h').write_text('static const unsigned char ref[]={' + ','.join(map(str,image)) + '};')
    slot = LOADER.parent/'monitor/memory'
    (out/'CMakeLists.txt').write_text(f'''cmake_minimum_required(VERSION 3.21)
project(offline C)
enable_testing()
add_subdirectory("{(SDK/'bsp/memory').as_posix()}" mem)
add_subdirectory("{slot.as_posix()}" slot)
add_executable(receive "{(HERE/'receive.c').as_posix()}")
target_include_directories(receive PRIVATE "${{CMAKE_CURRENT_SOURCE_DIR}}")
target_link_libraries(receive PRIVATE yl_slot)
add_test(NAME compact_hello COMMAND receive)
''')
    subprocess.run(['cmake','-S',out,'-B',out/'build'],check=True)
    subprocess.run(['cmake','--build',out/'build','--config','Debug'],check=True)
    subprocess.run(['ctest','--test-dir',out/'build','-C','Debug','--output-on-failure'],check=True)
