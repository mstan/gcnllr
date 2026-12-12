# SPDX-License-Identifier: MIT
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import object_cache
import recompcore_build
import title_build
import title_selections


def completed(stdout):
    return subprocess.CompletedProcess([], 0, stdout=stdout, stderr="")


class ObjectCache(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.root = Path(self.directory.name)

    def tearDown(self):
        self.directory.cleanup()

    def test_absent_option_requests_nothing(self):
        self.assertIsNone(object_cache.resolve(None, environ={}))
        self.assertIsNone(object_cache.resolve(None, environ={object_cache.ENVIRONMENT: "  "}))
        with self.assertRaisesRegex(object_cache.ObjectCacheError, "needs --object-cache"):
            object_cache.resolve(None, "4G", environ={})

    def test_command_line_wins_over_environment(self):
        chosen = self.root / "cli"
        environ = {object_cache.ENVIRONMENT: str(self.root / "env"), object_cache.SIZE_ENVIRONMENT: "8G"}
        self.assertEqual(object_cache.resolve(chosen, environ=environ),
                         {"directory": chosen.resolve(), "max_size": "8G"})
        self.assertEqual(object_cache.resolve(None, environ=environ),
                         {"directory": (self.root / "env").resolve(), "max_size": "8G"})
        self.assertEqual(object_cache.resolve(chosen, "512M", environ=environ)["max_size"], "512M")
        self.assertEqual(object_cache.resolve(chosen, environ={})["max_size"], object_cache.DEFAULT_MAX_SIZE)
        self.assertEqual(object_cache.DEFAULT_MAX_SIZE, "20G")

    def test_invalid_requests_fail(self):
        with self.assertRaisesRegex(object_cache.ObjectCacheError, "absolute"):
            object_cache.resolve(Path("relative/cache"), environ={})
        for size in ("0G", "20", "lots", "-1G"):
            with self.subTest(size=size), self.assertRaisesRegex(object_cache.ObjectCacheError, "size"):
                object_cache.resolve(self.root, size, environ={})

    def test_missing_ccache_is_a_clear_error(self):
        with patch("shutil.which", return_value=None):
            with self.assertRaisesRegex(object_cache.ObjectCacheError, "needs ccache on the build PATH"):
                object_cache.prepare({"directory": self.root / "c", "max_size": "20G"}, {"PATH": ""},
                                     self.root / "work", self.root / "stats.log")
            with self.assertRaisesRegex(object_cache.ObjectCacheError, "needs ccache"):
                object_cache.require_launcher({"PATH": ""})

    def test_prepare_sets_an_exact_isolated_cache(self):
        cache = {"directory": self.root / "objects", "max_size": "12G"}
        work = self.root / "work"
        stats = work / "logs/ccache-stats.log"
        env = {"PATH": "bin", "CC": "gcc", "CXX": "g++", "CCACHE_DIR": "inherited",
               "CCACHE_SLOPPINESS": "time_macros", "ccache_basedir": "x"}
        with (patch("shutil.which", return_value="C:/tools/ccache.exe"),
              patch.object(object_cache, "compiler_identity", return_value="ab" * 32),
              patch("subprocess.run", return_value=completed("ccache version 4.10.2\nmore"))):
            prepared, arguments, record = object_cache.prepare(cache, env, work, stats)
        # Inherited settings are gone; the strict ones are pinned, so a shared
        # cache directory's or the system's ccache.conf cannot loosen hashing.
        self.assertEqual(prepared["CCACHE_SLOPPINESS"], "")
        self.assertNotIn("ccache_basedir", prepared)
        self.assertEqual(prepared["CCACHE_BASEDIR"], "")
        self.assertEqual(prepared["CCACHE_HASHDIR"], "1")
        self.assertEqual(prepared["CCACHE_IGNOREOPTIONS"], "")
        self.assertEqual(prepared["CCACHE_IGNOREHEADERS"], "")
        self.assertEqual(record["strict_environment"], object_cache.STRICT_ENVIRONMENT)
        self.assertEqual(prepared["CCACHE_DIR"], str(self.root / "objects"))
        self.assertEqual(prepared["CCACHE_MAXSIZE"], "12G")
        self.assertEqual(prepared["CCACHE_COMPILERCHECK"], "string:" + "ab" * 32)
        self.assertEqual(prepared["CCACHE_STATSLOG"], str(stats))
        # Empty: only the guest targets' command-line base_dir sets one.
        self.assertEqual(stats.read_text(), "")
        self.assertTrue((self.root / "objects").is_dir())
        self.assertEqual(arguments, ["-DCMAKE_C_COMPILER_LAUNCHER=C:/tools/ccache.exe",
                                     "-DCMAKE_CXX_COMPILER_LAUNCHER=C:/tools/ccache.exe",
                                     "-DGCNLLR_OBJECT_CACHE_LAUNCHER=C:/tools/ccache.exe",
                                     "-DGCNLLR_OBJECT_CACHE_BASE_DIR=" + work.resolve().as_posix()])
        self.assertEqual(record["version"], "ccache version 4.10.2")
        self.assertEqual(record["max_size"], "12G")
        self.assertEqual(env["CCACHE_DIR"], "inherited")  # the caller's environment is untouched

    @unittest.skipUnless(shutil.which("ccache") and shutil.which("gcc"), "needs ccache and gcc")
    def test_shared_cache_config_cannot_loosen_hashing(self):
        # A real ccache: a pre-existing cache directory configuration that
        # loosens hashing is overridden by the prepared environment, and the
        # guest targets' command-line base_dir still wins over it.
        directory = self.root / "objects"
        directory.mkdir()
        (directory / "ccache.conf").write_text(
            "sloppiness = time_macros,include_file_mtime\nbase_dir = " + self.root.as_posix() +
            "\nhash_dir = false\nignore_options = -O2\nignore_headers_in_manifest = " + self.root.as_posix() + "\n",
            encoding="utf-8")
        work = self.root / "work"
        work.mkdir()
        env, arguments, _ = object_cache.prepare({"directory": directory, "max_size": "1G"}, dict(os.environ), work,
                                                 work / "stats.log")
        launcher = arguments[0].split("=", 1)[1]
        shown = subprocess.run([launcher, "--show-config"], capture_output=True, text=True, env=env,
                               check=True).stdout
        settings = {}
        for line in shown.splitlines():
            origin, _, setting = line.partition(") ")
            key, _, value = setting.partition(" = ")
            settings[key.strip()] = (origin.lstrip("("), value.strip())
        for key, value in (("sloppiness", ""), ("base_dir", ""), ("hash_dir", "true"), ("ignore_options", ""),
                           ("ignore_headers_in_manifest", "")):
            self.assertEqual(settings[key], ("environment", value), key)
        self.assertEqual(settings["max_size"][1].replace(" ", ""), "1.0GB")
        # The guest targets' base_dir=<work root> launcher argument outranks it.
        (work / "unit.c").write_text("int unit(void) { return 1; }\n", encoding="utf-8")
        log = work / "ccache.log"
        subprocess.run([launcher, "base_dir=" + work.as_posix(), "gcc", "-c", "unit.c", "-o", "unit.o"], cwd=work,
                       env={**env, "CCACHE_LOGFILE": str(log)}, check=True, capture_output=True)
        text = log.read_text(encoding="utf-8", errors="replace")
        self.assertIn("(command line) base_dir = ", text)
        self.assertIn("(environment) sloppiness = \n", text.replace("\r\n", "\n"))

    def test_size_bound_is_written_to_the_cache_directory_only(self):
        cache = {"directory": self.root / "objects", "max_size": "12G"}
        env = {"PATH": "bin", "CC": "gcc", "CXX": "g++", "CCACHE_CONFIGPATH": "C:/Users/me/ccache.conf"}
        with (patch("shutil.which", return_value="C:/tools/ccache.exe"),
              patch.object(object_cache, "compiler_identity", return_value="ab" * 32),
              patch("subprocess.run", return_value=completed("ccache version 4.10.2\n")) as run):
            _, _, record = object_cache.prepare(cache, env, self.root / "work", self.root / "stats.log")
        config = self.root / "objects" / "ccache.conf"
        calls = [call for call in run.call_args_list if "--set-config" in call.args[0]]
        self.assertEqual(len(calls), 1)
        self.assertEqual(calls[0].args[0], ["C:/tools/ccache.exe", "--set-config", "max_size=12G"])
        scoped = calls[0].kwargs["env"]
        self.assertEqual(scoped["CCACHE_DIR"], str(self.root / "objects"))
        # Never the user's configuration, even when the caller names one.
        self.assertEqual(scoped["CCACHE_CONFIGPATH"], str(config))
        self.assertEqual(record["config"], config.as_posix())
        failure = subprocess.CalledProcessError(1, [], stderr="invalid size")
        with (patch("shutil.which", return_value="C:/tools/ccache.exe"),
              patch.object(object_cache, "compiler_identity", return_value="ab" * 32),
              patch("subprocess.run", side_effect=failure)):
            with self.assertRaisesRegex(object_cache.ObjectCacheError, "invalid size"):
                object_cache.prepare(cache, env, self.root / "work", self.root / "stats.log")

    def toolchains(self):
        """Two installed gcc toolchains with different compiler contents."""
        roots = {}
        for name in ("old", "new"):
            tools = self.root / name / "bin"
            tools.mkdir(parents=True)
            for program in ("gcc.exe", "g++.exe", "cc1.exe", "cc1plus.exe", "as.exe"):
                (tools / program).write_bytes((name + program).encode())
            roots[name] = tools

        def which(name, path=None):
            if Path(name).is_absolute():
                return name if Path(name).is_file() else None
            candidate = Path(path) / (name if name.endswith(".exe") else name + ".exe")
            return str(candidate) if candidate.is_file() else None

        def run(command, **_kwargs):
            if command[1] == "--version":
                return completed(Path(command[0]).parent.parent.name + " gcc\n")
            return completed(str(Path(command[0]).parent / (command[1].split("=", 1)[1] + ".exe")) + "\n")
        return roots, which, run

    def test_identity_follows_the_compilers_the_tree_uses(self):
        roots, which, run = self.toolchains()
        tree = self.root / "tree"
        tree.mkdir()
        cmake_cache = tree / "CMakeCache.txt"
        old = {"PATH": str(roots["old"]), "CC": "gcc", "CXX": "g++"}
        new = {"PATH": str(roots["new"]), "CC": "gcc", "CXX": "g++"}
        with patch("shutil.which", side_effect=which), patch("subprocess.run", side_effect=run):
            # A new tree: the compilers configure receives now.
            self.assertEqual(object_cache.tree_compilers(old, cmake_cache)["CC"], roots["old"] / "gcc.exe")
            first = object_cache.compiler_identity(old, object_cache.tree_compilers(old, cmake_cache))
            # The configured tree records the old toolchain; Windows paths compare
            # without regard to case.
            cmake_cache.write_text(f"CMAKE_C_COMPILER:STRING={(roots['old'] / 'gcc.EXE').as_posix()}\n")
            self.assertEqual(object_cache.tree_compilers(old, cmake_cache)["CC"], roots["old"] / "gcc.EXE")
            cmake_cache.write_text(
                f"CMAKE_C_COMPILER:STRING={(roots['old'] / 'gcc.exe').as_posix()}\n"
                f"CMAKE_CXX_COMPILER:FILEPATH={(roots['old'] / 'g++.exe').as_posix()}\n")
            self.assertEqual(object_cache.compiler_identity(old, object_cache.tree_compilers(old, cmake_cache)),
                             first)
            # PATH now selects another toolchain: CMake would keep compiling with
            # the old one, so the identity of the new one must never label it.
            with self.assertRaisesRegex(object_cache.ObjectCacheError, "was configured with CMAKE_C_COMPILER"):
                object_cache.tree_compilers(new, cmake_cache)
            (roots["new"] / "ccache.exe").write_bytes(b"ccache")
            with self.assertRaisesRegex(object_cache.ObjectCacheError, "restore that toolchain"):
                object_cache.prepare({"directory": self.root / "objects", "max_size": "20G"}, new,
                                     self.root / "work", self.root / "stats.log", cmake_cache)
            # A fresh tree with the new toolchain has its own identity.
            self.assertNotEqual(object_cache.compiler_identity(new, object_cache.tree_compilers(new)), first)

    def test_compiler_identity_follows_compiler_contents(self):
        tools = self.root / "bin"
        tools.mkdir()
        for name in ("gcc.exe", "g++.exe", "cc1.exe", "cc1plus.exe", "as.exe"):
            (tools / name).write_bytes(name.encode())

        def which(name, path=None):
            candidate = tools / (Path(name).name if name.endswith(".exe") else name + ".exe")
            return str(candidate) if candidate.is_file() else None

        def run(command, **_kwargs):
            if command[1] == "--version":
                return completed("gcc 15.2.0\n")
            return completed(str(tools / (command[1].split("=", 1)[1] + ".exe")) + "\n")
        env = {"PATH": str(tools), "CC": "gcc", "CXX": "g++"}
        with patch("shutil.which", side_effect=which), patch("subprocess.run", side_effect=run):
            first = object_cache.compiler_identity(env)
            self.assertEqual(first, object_cache.compiler_identity(env))
            (tools / "cc1plus.exe").write_bytes(b"rebuilt compiler")
            self.assertNotEqual(first, object_cache.compiler_identity(env))

    def test_absent_option_clears_a_previous_launcher(self):
        cmake_cache = self.root / "CMakeCache.txt"
        self.assertEqual(object_cache.cleared_arguments(cmake_cache), [])
        cmake_cache.write_text("CMAKE_C_COMPILER_LAUNCHER:STRING=\nOTHER:BOOL=ON\n")
        self.assertEqual(object_cache.cleared_arguments(cmake_cache), [])
        cmake_cache.write_text("CMAKE_C_COMPILER_LAUNCHER:STRING=C:/ccache.exe\n")
        self.assertEqual(object_cache.cleared_arguments(cmake_cache),
                         ["-D" + name + "=" for name in object_cache.CMAKE_VARIABLES])

    def test_summary_counts_this_builds_compilations(self):
        stats = self.root / "stats.log"
        stats.write_text("\n".join([
            "# function-native\\abc\\dol\\unit_0001.c", "direct_cache_hit", "local_storage_hit",
            "# function-native\\abc\\dol\\unit_0002.c", "cache_miss", "direct_cache_miss",
            "# E:/cache/firmware/native/generated/chunks/chunk_01.c", "preprocessed_cache_hit",
            "# E:/src/gcnllr/src/recompcore/machine.c", "cache_miss",
            "# E:/work/native/app/CMakeFiles/pch.hxx.cxx", "could_not_use_precompiled_header",
            ""]))
        result = object_cache.summary(stats)
        self.assertEqual((result["calls"], result["hits"], result["misses"]), (5, 2, 2))
        self.assertEqual((result["direct_hits"], result["preprocessed_hits"]), (1, 1))
        self.assertEqual(result["uncacheable"], {"could_not_use_precompiled_header": 1})
        self.assertEqual(result["groups"]["function_native"], {"calls": 2, "hits": 1, "misses": 1, "uncacheable": 0})
        self.assertEqual(result["groups"]["firmware_chunks"]["hits"], 1)
        self.assertEqual(result["groups"]["other"], {"calls": 2, "hits": 0, "misses": 1, "uncacheable": 1})
        with self.assertRaises(object_cache.ObjectCacheError):
            object_cache.summary(self.root / "missing.log")


class Plumbing(unittest.TestCase):
    def test_host_build_command_line_and_environment(self):
        argv = ["recompcore_build.py", "--work-root", "W:/work", "--firmware-native", "W:/fw",
                "--object-cache", "G:/objects", "--object-cache-size", "16G"]
        with (patch.object(sys, "argv", argv), patch.object(recompcore_build, "build") as build,
              patch.object(recompcore_build, "work_root", side_effect=lambda value: Path(value)),
              patch("builtins.print")):
            recompcore_build.main()
        self.assertEqual(build.call_args.kwargs["object_cache"], Path("G:/objects"))
        self.assertEqual(build.call_args.kwargs["object_cache_size"], "16G")
        with (patch.object(sys, "argv", argv[:5]), patch.object(recompcore_build, "build") as build,
              patch.object(recompcore_build, "work_root", side_effect=lambda value: Path(value)),
              patch("builtins.print")):
            recompcore_build.main()
        # Absent: build() falls back to GCNLLR_OBJECT_CACHE, else no cache.
        self.assertIsNone(build.call_args.kwargs["object_cache"])
        self.assertIsNone(build.call_args.kwargs["object_cache_size"])

    def test_title_command_line_reaches_the_title_build(self):
        import title
        with tempfile.TemporaryDirectory() as directory:
            manifest = Path(directory) / "title.json"
            manifest.write_text(json.dumps({"input": {"kind": "disc"}}))
            argv = ["--title", str(manifest), "build", "--work-root", directory, "--bios", directory,
                    "--disc", str(manifest), "--object-cache", "G:/objects", "--object-cache-size", "10G"]
            with patch.object(title_build, "build", return_value="launcher") as build, patch("builtins.print"):
                self.assertEqual(title.main(argv), 0)
            self.assertEqual(build.call_args.kwargs["object_cache"], Path("G:/objects"))
            self.assertEqual(build.call_args.kwargs["object_cache_size"], "10G")
            with patch.object(title_build, "build", return_value="launcher") as build, patch("builtins.print"):
                title.main(argv[:-4])
            self.assertIsNone(build.call_args.kwargs["object_cache"])

    def test_host_keywords_only_for_a_requested_cache(self):
        self.assertEqual(title_build.cache_keywords(None), {})
        self.assertEqual(title_build.cache_keywords({"directory": Path("G:/o"), "max_size": "20G"}),
                         {"object_cache": Path("G:/o"), "object_cache_size": "20G"})

    def test_cache_is_a_build_entry_option_not_a_title_selection(self):
        for name in ("object_cache", "object_cache_size"):
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, "belongs to the build entry"):
                title_selections.host_keywords({name: "G:/objects"})

    def test_only_generated_guest_targets_use_a_relative_base_dir(self):
        text = (ROOT / "src/recompcore/CMakeLists.txt").read_text(encoding="utf-8")
        self.assertIn("foreach(_cached_target gcnllr_native_firmware gcnllr_native_apploader gcnllr-native-reset)", text)
        self.assertEqual(text.count("base_dir=${GCNLLR_OBJECT_CACHE_BASE_DIR}"), 2)
        self.assertNotIn("CCACHE_BASEDIR", text)


if __name__ == "__main__":
    unittest.main()
