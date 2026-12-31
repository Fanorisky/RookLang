import hashlib
import copy
import subprocess
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

import compare
import run


class ProvenanceTests(unittest.TestCase):
    def test_game_imports_use_one_copy_of_the_loop(self):
        with tempfile.TemporaryDirectory() as temp:
            engine = Path(temp)
            src = engine / 'examples/chess/src'
            src.mkdir(parents=True)
            (src / 'main.rk').write_text('import game\nimport game.state as state\n')
            (engine / 'lib/game').mkdir(parents=True)
            state = engine / 'lib/game/state.rk'
            state.write_text('import game\n')
            game = engine / 'lib/game.rk'
            game.write_text('    app.init()\n        present()\n    app.shutdown()\n')
            before = run.workload_info('chess', engine)
            entry, _ = run.prepare_game('chess', engine, engine / 'work')
            self.assertEqual((entry.parent / 'game/state.rk').read_text(), state.read_text())
            self.assertIn('frameSample()', (entry.parent / 'game.rk').read_text())
            self.assertNotIn('frameSample()', game.read_text())
            state.write_text('import game\nimport core\n')
            self.assertNotEqual(run.workload_info('chess', engine), before)

    def test_older_castrel_checkout(self):
        with tempfile.TemporaryDirectory() as temp:
            engine = Path(temp)
            (engine / 'examples').mkdir()
            (engine / 'lib').mkdir()
            (engine / 'examples/scene.rook').write_text('import game\n')
            (engine / 'lib/game.rook').write_text('    app.init()\n        present()\n    app.shutdown()\n')
            with patch.dict(run.GAMES, scene=3):
                files = run.workload_info('scene', engine)['files']
            paths = {item['path'] for item in files}
            self.assertIn('CastrelEngine/examples/scene.rook', paths)
            self.assertIn('CastrelEngine/lib/game.rook', paths)
            work = engine / 'work'
            work.mkdir()
            with patch.dict(run.GAMES, scene=3):
                entry, _ = run.prepare_game('scene', engine, work)
            self.assertEqual(entry.read_text(), 'import game\n')
            self.assertIn('frameSample()', (work / 'game.rook').read_text())
            (engine / 'examples/scene.rk').write_text('import game as g\n')
            self.assertEqual(run.game_source(engine / 'examples/scene.rk').suffix, '.rk')

    def test_separate_first_frame_of_each_run(self):
        def sample(args, seed):
            if '--screenshot' in args:
                args[-1].write_bytes(b'png')
            first = 100 if seed == 17 else 200
            return SimpleNamespace(stdout='', stderr=f'Castrel renderer=software frames=3\n'
                                   f'BENCH 3 {first + 6} 0 0 8 {first} 2 4\n')

        with tempfile.TemporaryDirectory() as temp, patch.dict(run.GAMES, scene=3), \
                patch.object(run, 'execute', sample):
            program = Path(temp) / 'game'
            program.touch()
            opts = SimpleNamespace(warmup=0, samples=2, check_allocations=False)
            result = run.measure('scene', {'native': [program]}, opts)
            metrics = result['targets']['native']['metrics']
            self.assertEqual(metrics['first_frame_ns'], 150)
            self.assertEqual(metrics['median_after_first_ns'], 3)
            self.assertEqual(metrics['median_frame_ns'], 4)

    def test_frame_metrics_use_nearest_rank_percentiles(self):
        metrics = run.frame_metrics(list(range(1, 101)))
        self.assertEqual(metrics['median_frame_ns'], 50.5)
        self.assertEqual(metrics['p95_frame_ns'], 95)
        self.assertEqual(metrics['p99_frame_ns'], 99)
        self.assertEqual(run.frame_metrics([]), {})

    def test_cmake_relwithdebinfo_suffix_matches_cmake_cache_spelling(self):
        self.assertEqual(run.cmake_config_suffix('RelWithDebInfo'), 'RELWITHDEBINFO')

    def test_renderer_info_records_backend_and_driver(self):
        info = run.renderer_info(
            'Castrel OpenGL: Mesa 25.0\nCastrel renderer=gl frames=60 draws=2\n')
        self.assertEqual(info, {'driver': 'Mesa 25.0', 'backend': 'gl'})

    def test_git_info_fingerprints_dirty_and_untracked_content(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            subprocess.run(['git', 'init', '-q', root], check=True)
            subprocess.run(['git', '-C', root, 'config', 'user.email', 'bench@example.invalid'],
                           check=True)
            subprocess.run(['git', '-C', root, 'config', 'user.name', 'Benchmark Test'], check=True)
            tracked = root / 'tracked.txt'
            tracked.write_text('baseline\n')
            subprocess.run(['git', '-C', root, 'add', 'tracked.txt'], check=True)
            subprocess.run(['git', '-C', root, 'commit', '-qm', 'baseline'], check=True)
            clean = run.git_info(root)
            self.assertTrue(clean['clean'])
            self.assertTrue(clean['revision'])

            tracked.write_text('changed\n')
            (root / 'untracked.txt').write_text('local input\n')
            dirty = run.git_info(root)
            self.assertFalse(dirty['clean'])
            self.assertNotEqual(dirty['status_sha256'], clean['status_sha256'])
            self.assertTrue(dirty['tracked_patch_sha256'])
            self.assertEqual(dirty['untracked_file_count'], 1)
            self.assertTrue(dirty['untracked_sha256'])
            self.assertNotIn('root', dirty)

    def test_dependency_pin_reads_gitlink_and_exported_revision(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            git = ['git', '-C', root, '-c', 'user.name=Bench', '-c', 'user.email=test@example.org',
                   '-c', 'commit.gpgsign=false']
            subprocess.run([*git, 'init', '-q'], check=True)
            sha = '1' * 40
            subprocess.run([*git, 'update-index', '--add', '--cacheinfo',
                            f'160000,{sha},deps/CastleVM'], check=True)
            subprocess.run([*git, 'commit', '-qm', 'pin'], check=True)
            declared = run.dependency_pin(root, 'CastleVM')
            self.assertEqual(declared, {'kind': 'git_submodule', 'commit': sha})
            selected = run.selected_dependency_info(root, None, 'CastleVM', '', declared)
            self.assertFalse(selected['present'])
            exported = root / 'export' / 'deps' / 'CastleVM'
            exported.mkdir(parents=True)
            (exported / '.revision').write_text(sha + '\n')
            (exported / 'CMakeLists.txt').write_text('project(CastleVM)')
            declared = run.dependency_pin(root / 'export', 'CastleVM')
            self.assertEqual(declared, {'kind': 'source_package', 'commit': sha})
            selected = run.selected_dependency_info(root / 'export', None, 'CastleVM', '', declared)
            self.assertEqual(selected['source_tree']['file_count'], 2)

    def test_dependency_pin_checks_archive_bytes(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root / 'deps').mkdir()
            archive = root / 'deps' / 'CastleVM.tar.gz'
            archive.write_bytes(b'pinned source')
            digest = run.sha256_file(archive)
            (root / 'deps' / 'CastleVM.cmake').write_text(
                f'set(UPSTREAM_COMMIT abc123)\nset(ARCHIVE_SHA256 {digest})\n')
            pin = run.dependency_pin(root, 'CastleVM')
            self.assertEqual(pin['commit'], 'abc123')
            self.assertEqual(pin['archive_sha256_actual'], digest)
            self.assertTrue(pin['archive_matches_pin'])

    def test_sdk_info_selects_active_cmake_configuration(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            source = root / 'source'
            (source / 'deps').mkdir(parents=True)
            build = root / 'build'
            prefix = build / 'sdk'
            (prefix / 'bin').mkdir(parents=True)
            (prefix / 'lib').mkdir()
            (prefix / 'bin' / 'rook').write_bytes(b'rook binary')
            (source / 'deps' / 'CastleVM.cmake').write_text(
                'set(UPSTREAM_COMMIT abc123)\nset(ARCHIVE_SHA256 def456)\n')
            override = root / 'private CastleVM source'
            override.mkdir()
            sysroot = root / 'private toolchain sysroot'
            (build / 'CMakeCache.txt').write_text(
                f'CMAKE_CACHEFILE_DIR:INTERNAL={build}\n'
                'CMAKE_PROJECT_NAME:STATIC=RookLang\n'
                f'CMAKE_HOME_DIRECTORY:INTERNAL={source}\n'
                'CMAKE_BUILD_TYPE:STRING=RelWithDebInfo\n'
                'CMAKE_CXX_FLAGS:STRING=-Wall\n'
                'CMAKE_CXX_FLAGS_RELWITHDEBINFO:STRING=-O2 -g\n'
                'CMAKE_EXE_LINKER_FLAGS_RELWITHDEBINFO:STRING=-fuse-ld=gold\n'
                f'CMAKE_SYSROOT:PATH={sysroot}\n'
                f'ROOK_CASTLEVM_SOURCE:PATH={override}\n')
            info = run.sdk_info(prefix, 'CastleVM', 'ROOK_CASTLEVM_SOURCE')
            self.assertTrue(info['cmake_cache_found'])
            self.assertEqual(info['active_configuration_flags']['build_type'], 'RelWithDebInfo')
            self.assertEqual(info['active_configuration_flags']['cxx_flags'], '-Wall -O2 -g')
            self.assertEqual(info['active_configuration_flags']['exe_linker_flags'], '-fuse-ld=gold')
            self.assertTrue(info['sysroot_configured'])
            self.assertEqual(info['sysroot_path_sha256'], hashlib.sha256(
                str(sysroot).encode()).hexdigest())
            self.assertEqual(info['declared_dependency_pin']['commit'], 'abc123')
            self.assertEqual(info['selected_dependency']['kind'], 'source_override')
            self.assertEqual(info['rook_binary']['sha256'], run.sha256_file(prefix / 'bin' / 'rook'))
            self.assertEqual(info['tree']['file_count'], 1)
            self.assertNotIn('prefix', info)
            encoded = str(info)
            self.assertNotIn(str(source), encoded)
            self.assertNotIn(str(override), encoded)
            self.assertNotIn(str(sysroot), encoded)

    def test_sdk_cache_rejects_unrelated_ancestor_and_wrong_project(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            source = root / 'source'
            (source / 'deps').mkdir(parents=True)
            (source / 'deps' / 'CastleVM.cmake').write_text('set(UPSTREAM_COMMIT abc123)\n')
            build = root / 'build'
            unrelated_sdk = build / 'other' / 'sdk'
            unrelated_sdk.mkdir(parents=True)
            (build / 'CMakeCache.txt').write_text(
                f'CMAKE_CACHEFILE_DIR:INTERNAL={build}\n'
                'CMAKE_PROJECT_NAME:STATIC=RookLang\n'
                f'CMAKE_HOME_DIRECTORY:INTERNAL={source}\n')
            info = run.sdk_info(unrelated_sdk, 'CastleVM', 'ROOK_CASTLEVM_SOURCE')
            self.assertFalse(info['cmake_cache_found'])
            self.assertIsNone(info['configured_source_current_state'])

            direct_sdk = build / 'sdk'
            direct_sdk.mkdir()
            (build / 'CMakeCache.txt').write_text(
                f'CMAKE_CACHEFILE_DIR:INTERNAL={build}\n'
                'CMAKE_PROJECT_NAME:STATIC=OtherProject\n'
                f'CMAKE_HOME_DIRECTORY:INTERNAL={source}\n')
            info = run.sdk_info(direct_sdk, 'CastleVM', 'ROOK_CASTLEVM_SOURCE')
            self.assertFalse(info['cmake_cache_found'])

    def test_castrel_sdk_chain_uses_selected_rook_source(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            engine = root / 'CastrelEngine'
            (engine / 'deps').mkdir(parents=True)
            rook_archive = b'pinned RookLang archive'
            rook_digest = hashlib.sha256(rook_archive).hexdigest()
            (engine / 'deps' / 'RookLang.tar.gz').write_bytes(rook_archive)
            (engine / 'deps' / 'RookLang.cmake').write_text(
                f'set(UPSTREAM_COMMIT rook-pinned)\nset(ARCHIVE_SHA256 {rook_digest})\n')
            build = root / 'build'
            prefix = build / 'sdk'
            (prefix / 'bin').mkdir(parents=True)
            (prefix / 'bin' / 'rook').write_bytes(b'castrel rook')
            selected_rook = build / '_deps' / f'RookLang-{rook_digest[:16]}'
            (selected_rook / 'deps').mkdir(parents=True)
            (selected_rook / 'deps' / 'CastleVM.cmake').write_text(
                'set(UPSTREAM_COMMIT castlevm-selected)\n'
                'set(ARCHIVE_SHA256 selected-sha)\n')
            (build / 'CMakeCache.txt').write_text(
                f'CMAKE_CACHEFILE_DIR:INTERNAL={build}\n'
                'CMAKE_PROJECT_NAME:STATIC=CastrelEngine\n'
                f'CMAKE_HOME_DIRECTORY:INTERNAL={engine}\n'
                'CASTREL_ROOK_SOURCE:PATH=\n')

            info = run.sdk_info(prefix, 'RookLang', 'CASTREL_ROOK_SOURCE')
            self.assertTrue(info['cmake_cache_found'])
            self.assertEqual(info['declared_dependency_pin']['commit'], 'rook-pinned')
            self.assertEqual(info['selected_dependency']['kind'], 'pinned_archive')
            self.assertEqual(info['selected_dependency']['archive_sha256'], rook_digest)
            self.assertEqual(
                info['selected_dependency']['transitive_castlevm_pin']['commit'],
                'castlevm-selected')

    def test_castrel_sdk_override_uses_override_rook_transitive_pin(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            engine = root / 'CastrelEngine'
            (engine / 'deps').mkdir(parents=True)
            (engine / 'deps' / 'RookLang.cmake').write_text(
                'set(UPSTREAM_COMMIT rook-declared)\nset(ARCHIVE_SHA256 declared-sha)\n')
            override = root / 'private RookLang override'
            (override / 'deps').mkdir(parents=True)
            (override / 'deps' / 'CastleVM.cmake').write_text(
                'set(UPSTREAM_COMMIT castlevm-override)\n'
                'set(ARCHIVE_SHA256 override-sha)\n')
            build = root / 'build'
            prefix = build / 'sdk'
            (prefix / 'bin').mkdir(parents=True)
            (prefix / 'bin' / 'rook').write_bytes(b'castrel rook')
            (build / 'CMakeCache.txt').write_text(
                f'CMAKE_CACHEFILE_DIR:INTERNAL={build}\n'
                'CMAKE_PROJECT_NAME:STATIC=CastrelEngine\n'
                f'CMAKE_HOME_DIRECTORY:INTERNAL={engine}\n'
                f'CASTREL_ROOK_SOURCE:PATH={override}\n')

            info = run.sdk_info(prefix, 'RookLang', 'CASTREL_ROOK_SOURCE')
            self.assertEqual(info['declared_dependency_pin']['commit'], 'rook-declared')
            self.assertEqual(info['selected_dependency']['kind'], 'source_override')
            self.assertEqual(
                info['selected_dependency']['transitive_castlevm_pin']['commit'],
                'castlevm-override')
            self.assertNotIn(str(override), str(info))

    def test_multiconfig_sdk_requires_selected_install_configuration(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            source = root / 'source'
            (source / 'deps').mkdir(parents=True)
            (source / 'deps' / 'CastleVM.cmake').write_text('set(UPSTREAM_COMMIT abc123)\n')
            build = root / 'build'
            prefix = build / 'sdk'
            (prefix / 'bin').mkdir(parents=True)
            (prefix / 'bin' / 'rook').write_bytes(b'rook binary')
            (build / 'CMakeCache.txt').write_text(
                f'CMAKE_CACHEFILE_DIR:INTERNAL={build}\n'
                'CMAKE_PROJECT_NAME:STATIC=RookLang\n'
                f'CMAKE_HOME_DIRECTORY:INTERNAL={source}\n'
                'CMAKE_CONFIGURATION_TYPES:STRING=Debug;Release;RelWithDebInfo;MinSizeRel\n')
            with self.assertRaisesRegex(ValueError, 'requires --sdk-config'):
                run.sdk_info(prefix, 'CastleVM', 'ROOK_CASTLEVM_SOURCE')
            info = run.sdk_info(prefix, 'CastleVM', 'ROOK_CASTLEVM_SOURCE', 'Release')
            self.assertEqual(
                info['active_configuration_flags']['selected_configuration'], 'Release')
            with self.assertRaisesRegex(ValueError, 'not an available CMake configuration'):
                run.sdk_info(prefix, 'CastleVM', 'ROOK_CASTLEVM_SOURCE', 'Profile')

    def test_compare_still_accepts_reports_without_provenance(self):
        target = {'metrics': {'ns': 100, 'allocations': 0}}
        case = {'answers': {'17': [42, '']}, 'picture_sha256': None,
                'targets': {'native': target}}
        report = {'cases': {'arithmetic': case}}
        self.assertEqual(compare.compare(report, report), 0)
        new_report = self.new_game_report({'backend': 'gl', 'driver': 'Mesa 25.0'})
        legacy_game_report = {'cases': new_report['cases']}
        for sample in legacy_game_report['cases']['scene']['targets']['native']['samples']:
            sample['renderer'] = {'backend': 'software'}
        self.assertEqual(compare.compare(legacy_game_report, new_report), 0)

    def test_compare_accepts_identical_new_renderer_metadata(self):
        report = self.new_game_report({'backend': 'gl', 'driver': 'Mesa 25.0'})
        self.assertEqual(compare.compare(report, report), 0)

    def test_compare_rejects_new_report_backend_or_driver_mismatch(self):
        before = self.new_game_report({'backend': 'gl', 'driver': 'Mesa 25.0'})
        backend_change = self.new_game_report({'backend': 'software'})
        driver_change = self.new_game_report({'backend': 'gl', 'driver': 'Mesa 24.0'})
        with self.assertRaisesRegex(ValueError, 'renderer/driver changed'):
            compare.compare(before, backend_change)
        with self.assertRaisesRegex(ValueError, 'renderer/driver changed'):
            compare.compare(before, driver_change)

    def test_compare_checks_every_measured_renderer_sample(self):
        before = self.new_game_report({'backend': 'gl', 'driver': 'Mesa 25.0'})
        after = self.new_game_report({'backend': 'gl', 'driver': 'Mesa 25.0'})
        after['cases']['scene']['targets']['native']['samples'][1]['renderer'] = {
            'backend': 'gl', 'driver': 'Mesa 24.0'}
        with self.assertRaisesRegex(ValueError, 'changed within the run'):
            compare.compare(before, after)

    def test_compare_rejects_incomparable_schema_v2_run_settings(self):
        before = self.new_game_report({'backend': 'software'})
        mutations = (
            ('host CPU/OS', lambda report: report['provenance']['machine'].__setitem__(
                'cpu_model', 'different CPU')),
            ('benchmark compiler versions', lambda report: report['provenance']['tools']['cc'].__setitem__(
                'version_output', 'different compiler')),
            ('native compiler flags', lambda report: report.__setitem__('native_flags', ['-O3'])),
            ('SDK CMake configuration', lambda report: report['provenance']['sdks']['rook'][
                'active_configuration_flags'].__setitem__('cxx_flags', '-O0')),
            ('benchmark protocol', lambda report: report['provenance']['run'].__setitem__(
                'measured_seeds', [17, 18, 19])),
            ('workload inputs', lambda report: report['provenance']['workloads']['scene'].__setitem__(
                'sha256', 'different workload')),
        )
        for label, mutate in mutations:
            candidate = copy.deepcopy(before)
            mutate(candidate)
            with self.subTest(label=label), self.assertRaisesRegex(ValueError, label):
                compare.compare(before, candidate)

    def test_compare_ignores_inactive_cmake_configuration_flags(self):
        before = self.new_game_report({'backend': 'software'})
        after = copy.deepcopy(before)
        for report in (before, after):
            sdk = report['provenance']['sdks']['rook']
            sdk['cmake_cache']['CMAKE_CONFIGURATION_TYPES'] = 'Debug;Release'
            sdk['active_configuration_flags']['build_type'] = None
            sdk['active_configuration_flags']['selected_configuration'] = 'Release'
            sdk['cmake_flags'] = {'CMAKE_CXX_FLAGS_DEBUG': '-g',
                                  'CMAKE_CXX_FLAGS_RELEASE': '-O3'}
        after['provenance']['sdks']['rook']['cmake_flags']['CMAKE_CXX_FLAGS_DEBUG'] = '-Og'
        self.assertEqual(compare.compare(before, after), 0)

    def test_compare_rejects_different_multiconfig_install_configurations(self):
        before = self.new_game_report({'backend': 'software'})
        after = copy.deepcopy(before)
        for report in (before, after):
            sdk = report['provenance']['sdks']['rook']
            sdk['cmake_cache']['CMAKE_CONFIGURATION_TYPES'] = 'Debug;Release'
            sdk['active_configuration_flags']['build_type'] = None
            sdk['active_configuration_flags']['selected_configuration'] = 'Release'
        after['provenance']['sdks']['rook']['active_configuration_flags'][
            'selected_configuration'] = 'Debug'
        with self.assertRaisesRegex(ValueError, 'SDK CMake configuration differ'):
            compare.compare(before, after)

    @staticmethod
    def new_game_report(renderer):
        sample = {'ns': 100, 'allocations': 0, 'renderer': renderer}
        second_sample = {'ns': 100, 'allocations': 0, 'renderer': dict(renderer)}
        case = {'answers': {'17': [60, '']}, 'picture_sha256': 'same',
                'targets': {'native': {'metrics': {'ns': 100, 'allocations': 0},
                                       'samples': [sample, second_sample]}}}
        return {'schema_version': 2,
                'native_flags': [],
                'provenance': {
                    'machine': {'platform': 'test-linux', 'cpu_model': 'test CPU'},
                    'tools': {'cc': {'command': 'cc', 'version_output': 'cc 1'},
                              'cxx': {'command': 'c++', 'version_output': 'c++ 1'},
                              'python': 'Python 3'},
                    'sdks': {'rook': {'cmake_cache_found': True,
                                      'cmake_cache': {'CMAKE_BUILD_TYPE': 'Release'},
                                      'cmake_flags': {'CMAKE_CXX_FLAGS_RELEASE': '-O3'},
                                      'cmake_compilers': {'cxx': {'version_output': 'c++ 1'}},
                                      'active_configuration_flags': {
                                          'selected_configuration': 'Release', 'cxx_flags': '-O3'}},
                             'castrel': {'cmake_cache_found': False,
                                         'active_configuration_flags': {'cxx_flags': ''}}},
                    'run': {'samples': 2, 'warmup': 0, 'warmup_seeds': [],
                            'measured_seeds': [17, 18], 'target_order': 'rotates', 'vm': False,
                            'renderer': 'auto', 'game_runtime_flags': {'scene': []},
                            'check_allocations': False},
                    'workloads': {'scene': {'sha256': 'same workload'}},
                },
                'cases': {'scene': case}}


if __name__ == '__main__':
    unittest.main()
