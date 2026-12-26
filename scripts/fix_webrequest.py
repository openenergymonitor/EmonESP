"""Compile a patched copy, without modifying installed dependencies."""
from pathlib import Path

Import("env")


def release_partial_file(build_env, node):
    src = Path(node.srcnode().get_abspath())
    if src.parent.parent.name != "ESP Async WebServer":
        return node
    source = src.read_text()
    start = "AsyncWebServerRequest::~AsyncWebServerRequest(){"
    if source.count(start) != 1 or "free(_itemBuffer)" in source.split(start)[1].split("\n}")[0]:
        raise RuntimeError("Review WebRequest cleanup against pinned 1.2.3")
    # This version initializes the pointer to null and clears it after a full
    # multipart boundary, but leaks 1460 bytes on a mid-file disconnect.
    fixed = source.replace(start, start + "\n  free(_itemBuffer);")
    dest = Path(build_env.subst("$BUILD_DIR")) / "patched" / "WebRequest.cpp"
    dest.parent.mkdir(parents=True, exist_ok=True)
    if not dest.exists() or dest.read_text() != fixed:
        dest.write_text(fixed)
    return build_env.File(str(dest))


env.AddBuildMiddleware(release_partial_file, "*WebRequest.cpp")
