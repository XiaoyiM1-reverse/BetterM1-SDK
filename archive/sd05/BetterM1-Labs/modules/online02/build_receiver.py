"""Build the data-only RAM receiver separately from RC1."""
from pathlib import Path
import sys
here = Path(__file__).resolve().parent
sys.path.insert(0, str(here.parent))
from p1a_logger import build
build.OUT = here.parents[1]/'out'/'online02'
build.OUT.mkdir(parents=True, exist_ok=True)
build.build(online=True)
(build.OUT/'LOGGER.ELF').replace(build.OUT/'RECEIVER.ELF')
