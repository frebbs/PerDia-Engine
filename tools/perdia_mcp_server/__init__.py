"""perdia_mcp_server: the parts of tools/perdia_mcp.py, the engine's Model Context Protocol server.

protocol.py   the wire: JSON-RPC over stdio, both eras of the protocol, tools/list and tools/call
run.py        one program run: no shell, a clean environment, a time limit, its process group killed
project.py    the repository, its build folders, programs and the names they offer; path checks
common.py     the pieces of an answer (command line, exit code, trimmed text, pictures)
png.py        a picture read, shrunk and written compressed (standard library only)
tools_build.py  build, test, list
tools_world.py  dump, why, dump_diff, playtest, replay
tools_look.py   snapshot, picture_check, budget_check
"""
