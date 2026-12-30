# ARM module execution model

With sibling BetterM1-SDK and YILoader source trees, ARM GNU tools and Python Unicorn 2.1.4, run `python -B modules/elf/run_unicorn_test.py` from the Labs root. Outputs are under `out/module/`. Only the runner is converted to a flat binary. The test module is passed intact to the SDK ELF reader, with a CRC computed on the host.

The runner binds the SDK RAM log and a synthetic clock to ABI v1. Cases cover reload, initialized and zero-filled data, negative return, incompatible services, bad CRC, both guard locations, busy state and recovery. Guard faults are injected by the logging callback. This model has one coherent address space, not a hardware cache model.
