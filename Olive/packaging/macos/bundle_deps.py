#!/usr/bin/env python3
"""Copy and rewrite non-system macOS dependencies into an app bundle.

macdeployqt copies Qt and the non-Qt libraries used by the app, but it does
not rewrite all load paths inside copied non-Qt dylibs or resolve every
@rpath dependency. This script walks every Mach-O file in the bundle,
copies missing non-system dylibs into Contents/Frameworks, rewrites all
load paths to bundle-relative paths, and removes external rpaths.
"""

import hashlib
import os
import shutil
import stat
import subprocess
import sys

SYSTEM_PREFIXES = (
    "/usr/lib/",
    "/System/Library/",
    "/Library/Apple/",
)


def fail(message):
    print("ERROR: " + message, file=sys.stderr)
    sys.exit(1)


def run_tool(args, check=True):
    result = subprocess.run(
        args, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True
    )
    if check and result.returncode != 0:
        fail(
            "{} failed: {}".format(
                " ".join(args), result.stderr.strip() or result.stdout.strip()
            )
        )
    return result


def is_macho(path):
    if not os.path.isfile(path) or os.path.islink(path):
        return False
    result = subprocess.run(
        ["file", "-b", path], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True
    )
    return result.returncode == 0 and "Mach-O" in result.stdout


def otool_dependencies(path):
    output = run_tool(["otool", "-L", path]).stdout.splitlines()
    deps = []
    for line in output[1:]:
        fields = line.strip().split()
        if fields:
            deps.append(fields[0])
    return deps


def otool_install_id(path):
    lines = run_tool(["otool", "-D", path]).stdout.splitlines()
    if len(lines) > 1 and lines[1].strip():
        return lines[1].strip()
    return None


def otool_rpaths(path):
    lines = run_tool(["otool", "-l", path]).stdout.splitlines()
    rpaths = []
    index = 0
    while index < len(lines):
        if lines[index].strip() == "cmd LC_RPATH":
            for follow in range(index + 1, min(index + 8, len(lines))):
                text = lines[follow].strip()
                if text.startswith("path "):
                    rpaths.append(text.split()[1])
                    break
        index += 1
    return rpaths


def is_inside(path, root):
    try:
        return os.path.commonpath([os.path.abspath(path), root]) == root
    except ValueError:
        return False


def main():
    if len(sys.argv) < 2:
        fail("usage: bundle_deps.py path/to/OlivePLUS.app")

    app = os.path.abspath(sys.argv[1])
    contents = os.path.join(app, "Contents")
    macos_dir = os.path.join(contents, "MacOS")
    frameworks_dir = os.path.join(contents, "Frameworks")
    if not os.path.isdir(frameworks_dir):
        fail("missing Contents/Frameworks in " + app)

    brew_prefix = subprocess.check_output(["brew", "--prefix"], text=True).strip()
    search_dirs = [os.path.join(brew_prefix, "lib")]
    for entry in sorted(os.listdir(os.path.join(brew_prefix, "opt"))):
        candidate = os.path.join(brew_prefix, "opt", entry, "lib")
        if os.path.isdir(candidate):
            search_dirs.append(candidate)
    for candidate in ("/usr/local/lib", "/opt/local/lib"):
        if os.path.isdir(candidate):
            search_dirs.append(candidate)

    # Start with every Mach-O already in the bundle, then append each dylib
    # copied while processing dependencies until no new files remain.
    queue = []
    for root, _, files in os.walk(app):
        for name in files:
            path = os.path.join(root, name)
            if is_macho(path):
                queue.append(path)

    processed = set()
    copied_by_realpath = {}
    changed_references = 0
    copied_libraries = 0

    def bundle_reference(target):
        target = os.path.abspath(target)
        if is_inside(target, frameworks_dir):
            relative = os.path.relpath(target, frameworks_dir)
            return "@executable_path/../Frameworks/" + relative.replace(os.sep, "/")
        if is_inside(target, macos_dir):
            relative = os.path.relpath(target, macos_dir)
            return "@executable_path/" + relative.replace(os.sep, "/")
        fail("dependency is outside Frameworks/MacOS: " + target)

    def use_existing_or_copy(source, name_hint):
        nonlocal copied_libraries
        for candidate_name in (
            name_hint,
            os.path.basename(source),
            os.path.basename(os.path.realpath(source)),
        ):
            if not candidate_name:
                continue
            existing = os.path.join(frameworks_dir, candidate_name)
            if os.path.isfile(existing):
                return bundle_reference(existing)

        real_source = os.path.realpath(source)
        if not os.path.isfile(real_source):
            fail("cannot find dependency source: " + source)

        if real_source in copied_by_realpath:
            return bundle_reference(copied_by_realpath[real_source])

        destination = os.path.join(frameworks_dir, os.path.basename(real_source))
        if os.path.exists(destination):
            digest = hashlib.sha1(real_source.encode("utf-8")).hexdigest()[:8]
            root, ext = os.path.splitext(os.path.basename(real_source))
            destination = os.path.join(frameworks_dir, root + "." + digest + ext)

        shutil.copyfile(real_source, destination)
        os.chmod(
            destination,
            os.stat(destination).st_mode | stat.S_IWUSR | stat.S_IRUSR,
        )
        reference = bundle_reference(destination)
        run_tool(["install_name_tool", "-id", reference, destination])
        copied_by_realpath[real_source] = destination
        copied_libraries += 1
        queue.append(destination)
        return reference

    def resolve_dependency(dep, current_file):
        if dep.startswith(SYSTEM_PREFIXES):
            return None

        if dep.startswith("@executable_path/"):
            target = os.path.normpath(
                os.path.join(macos_dir, dep[len("@executable_path/") :])
            )
            if os.path.exists(target):
                return bundle_reference(target)
            fail("{} links to missing library: {}".format(current_file, dep))

        if dep.startswith("@loader_path/"):
            target = os.path.normpath(
                os.path.join(os.path.dirname(current_file), dep[len("@loader_path/") :])
            )
            if os.path.exists(target):
                return bundle_reference(target)
            fail("{} links to missing library: {}".format(current_file, dep))

        if dep.startswith("@rpath/"):
            suffix = dep[len("@rpath/") :]
            candidates = []
            for rpath in otool_rpaths(current_file):
                if rpath.startswith("@executable_path/"):
                    base = os.path.normpath(
                        os.path.join(macos_dir, rpath[len("@executable_path/") :])
                    )
                elif rpath.startswith("@loader_path/"):
                    base = os.path.normpath(
                        os.path.join(
                            os.path.dirname(current_file),
                            rpath[len("@loader_path/") :],
                        )
                    )
                elif rpath.startswith("/"):
                    base = rpath
                else:
                    continue
                candidates.append(os.path.join(base, suffix))
            candidates.append(os.path.join(frameworks_dir, suffix))
            for candidate in candidates:
                if os.path.exists(candidate) and is_inside(candidate, app):
                    return bundle_reference(candidate)
            for directory in search_dirs:
                candidate = os.path.join(directory, suffix)
                if os.path.exists(candidate):
                    return use_existing_or_copy(candidate, os.path.basename(suffix))
            fail("{} links to an unresolved library: {}".format(current_file, dep))

        if dep.startswith("/"):
            target = os.path.normpath(dep)
            if not os.path.exists(target):
                # An absolute dependency may already have been copied into the
                # bundle by macdeployqt under the same file name.
                existing = os.path.join(frameworks_dir, os.path.basename(target))
                if os.path.isfile(existing):
                    return bundle_reference(existing)
                fail("{} links to a missing library: {}".format(current_file, dep))
            if is_inside(target, app):
                return bundle_reference(target)
            return use_existing_or_copy(target, os.path.basename(target))

        if dep.startswith("@"):
            fail("{} links to an unsupported library path: {}".format(current_file, dep))

        # Bare library name: prefer a bundled copy, then Homebrew/system paths.
        existing = os.path.join(frameworks_dir, dep)
        if os.path.isfile(existing):
            return bundle_reference(existing)
        for directory in search_dirs:
            candidate = os.path.join(directory, dep)
            if os.path.exists(candidate):
                return use_existing_or_copy(candidate, os.path.basename(dep))
        fail("{} links to an unresolved library: {}".format(current_file, dep))

    index = 0
    while index < len(queue):
        path = queue[index]
        index += 1
        if path in processed or not os.path.exists(path):
            continue
        processed.add(path)

        install_id = otool_install_id(path)
        for dep in otool_dependencies(path):
            if dep == install_id:
                continue
            new_reference = resolve_dependency(dep, path)
            if new_reference is None or new_reference == dep:
                continue
            os.chmod(path, os.stat(path).st_mode | stat.S_IWUSR)
            run_tool(["install_name_tool", "-change", dep, new_reference, path])
            changed_references += 1

        # All non-system dependencies now use @executable_path; rpaths are not
        # needed and external Homebrew rpaths would break on a clean machine.
        for rpath in otool_rpaths(path):
            os.chmod(path, os.stat(path).st_mode | stat.S_IWUSR)
            run_tool(["install_name_tool", "-delete_rpath", rpath, path])

    print(
        "Bundled {} libraries and rewrote {} load paths.".format(
            copied_libraries, changed_references
        )
    )


if __name__ == "__main__":
    main()
