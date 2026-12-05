# SPDX-License-Identifier: GPL-3.0-or-later
# Local syntax checks without the Windows SDK: a header with the right name and an empty shader.
# Never used for a build that runs; CI and releases compile with fxc.
file(WRITE "${OUT}" "// stub for ${SRC} ${ENTRY} ${PROFILE}\nconst unsigned char ${VAR}[] = {0};\n")
