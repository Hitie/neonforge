"""Validate actual distributables and run the extracted native SDK example."""
import hashlib
import importlib.util
import json
import shutil
import subprocess
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

SOURCE = Path(__file__).resolve().parents[1]
BUILD = Path(sys.argv[1]).resolve()
sys.argv = sys.argv[:1]
module_path = SOURCE / 'tools/package_sdk.py'
assert module_path.exists(), 'SDK/source distribution builder is not implemented'
spec = importlib.util.spec_from_file_location('package_sdk', module_path)
package_sdk = importlib.util.module_from_spec(spec)
spec.loader.exec_module(package_sdk)


class DistributionTests(unittest.TestCase):
    def test_extracted_sdk_lua_session_example_uses_shipped_host(self):
        result=package_sdk.build_distributions(SOURCE,BUILD,self.root/'dist')
        with zipfile.ZipFile(self.root/'dist'/result['sdk']['name']) as archive:archive.extractall(self.root/'lua-session-sdk')
        sdk=next((self.root/'lua-session-sdk').iterdir())
        self.assertTrue((sdk/'docs/lua-sessions.md').is_file())
        run=subprocess.run([str(sdk/'runtime/neonforge.exe'),'run',str(sdk/'examples/sessions'),str(self.root/'session-data'),'--ticks','3'],cwd=sdk,capture_output=True,timeout=20)
        self.assertEqual(run.returncode,0,run.stdout+run.stderr)
        report=json.loads(run.stdout)
        for key in ('remaining_contexts','remaining_tasks','remaining_subscriptions'):self.assertEqual(report[key],0)
        saved=self.root/'session-data/settings/org.neonforge.lua.sessions/session.json'
        self.assertEqual(json.loads(saved.read_text()),{'generation':'1','answer':42,'game_tested':False})

    def test_extracted_sdk_session_cycle_and_recompiled_c_client(self):
        result=package_sdk.build_distributions(SOURCE,BUILD,self.root/'dist')
        with zipfile.ZipFile(self.root/'dist'/result['sdk']['name']) as archive:archive.extractall(self.root/'session-sdk')
        sdk=next((self.root/'session-sdk').iterdir())
        self.assertTrue((sdk/'include/neonforge/session.h').is_file())
        self.assertTrue((sdk/'docs/sessions.md').is_file())
        expected={'generations':2,'callbacks':1,'cancelled_pending_tasks':1,'remaining_contexts':0,'activation_authorized':False,'engine_adapter_ready':False,'game_tested':False}
        def exercise(binary,directory):
            run=subprocess.run([str(binary)],cwd=directory,capture_output=True,timeout=15)
            self.assertEqual(run.returncode,0,run.stdout+run.stderr)
            self.assertEqual(json.loads(run.stdout),expected)
        exercise(sdk/'runtime/nf_session_example.exe',sdk)
        project=self.root/'session-client';project.mkdir()
        (project/'CMakeLists.txt').write_text('cmake_minimum_required(VERSION 3.25)\nproject(SessionClient LANGUAGES C)\nset(CMAKE_C_STANDARD 11)\nset(CMAKE_C_STANDARD_REQUIRED ON)\nadd_executable(session_client "'+(sdk/'examples/native/session_cycle.c').as_posix()+'")\ntarget_include_directories(session_client PRIVATE "'+(sdk/'include').as_posix()+'")\ntarget_link_libraries(session_client PRIVATE "'+(sdk/'lib/NeonForge.Core.lib').as_posix()+'")\n')
        for command in (['cmake','-S',str(project),'-B',str(project/'build'),'-A','x64'],['cmake','--build',str(project/'build'),'--config','Release']):
            built=subprocess.run(command,capture_output=True,timeout=120)
            self.assertEqual(built.returncode,0,built.stdout+built.stderr)
        binary=project/'build/Release/session_client.exe'
        shutil.copy2(sdk/'runtime/NeonForge.Core.dll',binary.parent/'NeonForge.Core.dll')
        exercise(binary,project)

    def test_extracted_sdk_linkage_inspector_and_native_consumer(self):
        result=package_sdk.build_distributions(SOURCE,BUILD,self.root/'dist')
        with zipfile.ZipFile(self.root/'dist'/result['sdk']['name']) as archive:archive.extractall(self.root/'linkage-sdk')
        sdk=next((self.root/'linkage-sdk').iterdir())
        run=subprocess.run([str(sdk/'tools/nf_image.exe'),'linkage',str(sdk/'runtime/NeonForge.Core.dll')],capture_output=True,timeout=20)
        self.assertEqual(run.returncode,0,run.stdout+run.stderr);report=json.loads(run.stdout)
        self.assertGreater(int(report['import_count']),0)
        self.assertFalse(report['imports_resolved']);self.assertFalse(report['relocations_applied'])
        self.assertFalse(report['activation_authorized']);self.assertFalse(report['game_tested'])
        self.assertTrue((sdk/'docs/linkage-metadata.md').is_file())
        project=self.root/'linkage-client';project.mkdir()
        (project/'CMakeLists.txt').write_text('cmake_minimum_required(VERSION 3.25)\nproject(LinkageClient LANGUAGES CXX)\nset(CMAKE_CXX_STANDARD 20)\nadd_executable(linkage_client "'+(sdk/'examples/native/linkage_ranges.cpp').as_posix()+'")\ntarget_include_directories(linkage_client PRIVATE "'+(sdk/'include').as_posix()+'")\ntarget_link_libraries(linkage_client PRIVATE "'+(sdk/'lib/NeonForge.Image.lib').as_posix()+'")\n')
        for command in (['cmake','-S',str(project),'-B',str(project/'build'),'-A','x64'],['cmake','--build',str(project/'build'),'--config','Release']):
            built=subprocess.run(command,capture_output=True,timeout=120)
            self.assertEqual(built.returncode,0,built.stdout+built.stderr)
        run=subprocess.run([str(project/'build/Release/linkage_client.exe')],capture_output=True,timeout=20)
        self.assertEqual(run.returncode,0,run.stdout+run.stderr)
        self.assertEqual(json.loads(run.stdout),{'imports':'1','relocations':'1','exclusive_ends':True,'imports_resolved':False,'relocations_applied':False,'activation_authorized':False,'engine_adapter_ready':False,'game_tested':False})

    def test_extracted_sdk_unwind_inspector_and_native_consumer(self):
        result=package_sdk.build_distributions(SOURCE,BUILD,self.root/'dist')
        with zipfile.ZipFile(self.root/'dist'/result['sdk']['name']) as archive:archive.extractall(self.root/'unwind-sdk')
        sdk=next((self.root/'unwind-sdk').iterdir());tool=sdk/'tools/nf_image.exe';image=sdk/'runtime/NeonForge.Core.dll'
        run=subprocess.run([str(tool),'inspect',str(image),'--symbol','nf_get_api'],capture_output=True,timeout=20)
        self.assertEqual(run.returncode,0,run.stdout+run.stderr);symbol=json.loads(run.stdout)
        run=subprocess.run([str(tool),'unwind',str(image),'--rva',symbol['rva']],capture_output=True,timeout=20)
        self.assertEqual(run.returncode,0,run.stdout+run.stderr);report=json.loads(run.stdout)
        self.assertTrue(report['found']);self.assertGreater(int(report['function_count']),0)
        self.assertFalse(report['activation_authorized']);self.assertFalse(report['game_tested'])
        self.assertTrue((sdk/'docs/unwind-metadata.md').is_file())
        project=self.root/'unwind-client';project.mkdir()
        (project/'CMakeLists.txt').write_text('cmake_minimum_required(VERSION 3.25)\nproject(UnwindClient LANGUAGES CXX)\nset(CMAKE_CXX_STANDARD 20)\nadd_executable(unwind_client "'+(sdk/'examples/native/unwind_ranges.cpp').as_posix()+'")\ntarget_include_directories(unwind_client PRIVATE "'+(sdk/'include').as_posix()+'")\ntarget_link_libraries(unwind_client PRIVATE "'+(sdk/'lib/NeonForge.Image.lib').as_posix()+'")\n')
        for command in (['cmake','-S',str(project),'-B',str(project/'build'),'-A','x64'],['cmake','--build',str(project/'build'),'--config','Release']):
            built=subprocess.run(command,capture_output=True,timeout=120)
            self.assertEqual(built.returncode,0,built.stdout+built.stderr)
        run=subprocess.run([str(project/'build/Release/unwind_client.exe')],capture_output=True,timeout=20)
        self.assertEqual(run.returncode,0,run.stdout+run.stderr)
        self.assertEqual(json.loads(run.stdout),{'declared_begin':'4096','declared_end':'4128','exclusive_end':True,'activation_authorized':False,'engine_adapter_ready':False,'game_tested':False})

    def test_extracted_sdk_symbol_contract(self):
        result=package_sdk.build_distributions(SOURCE,BUILD,self.root/'dist')
        with zipfile.ZipFile(self.root/'dist'/result['sdk']['name']) as archive:archive.extractall(self.root/'contract-sdk')
        sdk=next((self.root/'contract-sdk').iterdir())
        image=sdk/'runtime/NeonForge.Core.dll';tool=sdk/'tools/nf_image.exe'
        run=subprocess.run([str(tool),'inspect',str(image),'--symbol','nf_get_api'],capture_output=True,timeout=20)
        self.assertEqual(run.returncode,0,run.stdout+run.stderr)
        found=json.loads(run.stdout);data=image.read_bytes();offset=int(found['span']['file_offset'])
        contract=json.loads((sdk/'examples/native/image-contract.json').read_bytes())
        contract['image_sha256']=hashlib.sha256(data).hexdigest()
        contract['symbols'][0].update(expected_rva=found['rva'],length='1',sha256=hashlib.sha256(data[offset:offset+1]).hexdigest())
        path=self.root/'contract.json';path.write_text(json.dumps(contract))
        run=subprocess.run([str(tool),'verify',str(image),str(path)],capture_output=True,timeout=20)
        self.assertEqual(run.returncode,0,run.stdout+run.stderr)
        report=json.loads(run.stdout)
        self.assertEqual(report['status'],'static_contract_match')
        self.assertEqual(report['matched'],'1')
        self.assertFalse(report['activation_authorized'])
        self.assertFalse(report['engine_adapter_ready'])
        self.assertFalse(report['game_tested'])
        self.assertTrue((sdk/'schemas/image-contract.schema.json').is_file())
        self.assertTrue((sdk/'docs/symbol-contracts.md').is_file())

    def test_extracted_sdk_image_tool_and_static_consumer(self):
        result=package_sdk.build_distributions(SOURCE,BUILD,self.root/'dist')
        with zipfile.ZipFile(self.root/'dist'/result['sdk']['name']) as archive:archive.extractall(self.root/'image-sdk')
        sdk=next((self.root/'image-sdk').iterdir())
        run=subprocess.run([str(sdk/'tools/nf_image.exe'),'inspect',str(sdk/'runtime/NeonForge.Core.dll'),'--symbol','nf_get_api'],capture_output=True,timeout=20)
        self.assertEqual(run.returncode,0,run.stdout+run.stderr)
        report=json.loads(run.stdout)
        self.assertTrue(report['found'])
        self.assertFalse(report['activation_authorized'])
        self.assertFalse(report['game_tested'])
        self.assertTrue((sdk/'docs/image-metadata.md').is_file())
        project=self.root/'image-client';project.mkdir()
        (project/'CMakeLists.txt').write_text('cmake_minimum_required(VERSION 3.25)\nproject(ImageClient LANGUAGES CXX)\nset(CMAKE_CXX_STANDARD 20)\nadd_executable(image_client "'+(sdk/'examples/native/image_ranges.cpp').as_posix()+'")\ntarget_include_directories(image_client PRIVATE "'+(sdk/'include').as_posix()+'")\ntarget_link_libraries(image_client PRIVATE "'+(sdk/'lib/NeonForge.Image.lib').as_posix()+'")\n')
        for command in (['cmake','-S',str(project),'-B',str(project/'build'),'-A','x64'],['cmake','--build',str(project/'build'),'--config','Release']):
            built=subprocess.run(command,capture_output=True,timeout=120)
            self.assertEqual(built.returncode,0,built.stdout+built.stderr)
        run=subprocess.run([str(project/'build/Release/image_client.exe')],capture_output=True,timeout=20)
        self.assertEqual(run.returncode,0,run.stdout+run.stderr)
        self.assertEqual(json.loads(run.stdout),{'file_offset':'512','bytes':'16','padding_refused':True,'activation_authorized':False,'engine_adapter_ready':False,'game_tested':False})

    def test_extracted_sdk_adapter_identity_policy(self):
        result=package_sdk.build_distributions(SOURCE,BUILD,self.root/'dist')
        with zipfile.ZipFile(self.root/'dist'/result['sdk']['name']) as archive:archive.extractall(self.root/'policy-sdk')
        sdk=next((self.root/'policy-sdk').iterdir())
        metadata=self.root/'synthetic-metadata.bin';metadata.write_bytes(b'original offline fixture metadata')
        baseline=json.loads((sdk/'adapters/steam-2.5-26161058.json').read_text())
        baseline['executable_sha256']=hashlib.sha256((sdk/'runtime/nf_window_host.exe').read_bytes()).hexdigest()
        baseline['address_metadata_sha256']=hashlib.sha256(metadata.read_bytes()).hexdigest()
        path=self.root/'synthetic-baseline.json';path.write_text(json.dumps(baseline))
        run=subprocess.run([sys.executable,'-O',str(sdk/'tools/adapter_policy.py'),str(path),'--image',str(sdk/'runtime/nf_window_host.exe'),'--metadata',str(metadata)],capture_output=True,timeout=30)
        self.assertEqual(run.returncode,0,run.stderr)
        report=json.loads(run.stdout)
        self.assertEqual(report['status'],'identity_match')
        self.assertFalse(report['activation_authorized'])
        self.assertFalse(report['engine_adapter_ready'])
        self.assertFalse(report['game_tested'])
        self.assertTrue((sdk/'schemas/adapter-baseline.schema.json').is_file())

    def test_extracted_sdk_window_bridge(self):
        result=package_sdk.build_distributions(SOURCE,BUILD,self.root/'dist')
        with zipfile.ZipFile(self.root/'dist'/result['sdk']['name']) as archive:archive.extractall(self.root/'window-sdk')
        sdk=next((self.root/'window-sdk').iterdir())
        run=subprocess.run([sys.executable,'-O',str(sdk/'tools/window_smoke.py'),'--runtime',str(sdk/'runtime'),'--cycles','3'],
                           cwd=sdk,capture_output=True,timeout=30)
        self.assertEqual(run.returncode,0,run.stderr)
        report=json.loads(run.stdout)
        self.assertEqual(report['core_version'],package_sdk.VERSION.split('-')[0])
        self.assertEqual((report['cycles'],report['answer'],report['callbacks_per_cycle']),(3,42,8))
        self.assertTrue(report['core_cleanup_verified'])
        self.assertTrue(report['bootstrap_resident_until_exit'])
        self.assertFalse(report['game_tested'])

    def test_extracted_sdk_structured_native_values(self):
        result=package_sdk.build_distributions(SOURCE,BUILD,self.root/'dist')
        with zipfile.ZipFile(self.root/'dist'/result['sdk']['name']) as archive:archive.extractall(self.root/'data-sdk')
        sdk=next((self.root/'data-sdk').iterdir())
        def check(binary):
            run=subprocess.run([str(binary)],cwd=sdk,capture_output=True,timeout=30)
            self.assertEqual(run.returncode,0,run.stderr)
            self.assertEqual(json.loads(run.stdout)['value'][0]['value'],[1,2,3])
        check(sdk/'runtime/nf_data_values_example.exe')
        project=self.root/'data-client';project.mkdir()
        (project/'CMakeLists.txt').write_text('cmake_minimum_required(VERSION 3.25)\nproject(DataClient LANGUAGES C)\nset(CMAKE_C_STANDARD 11)\nadd_executable(data_client "'+(sdk/'examples/native/data_values.c').as_posix()+'")\ntarget_include_directories(data_client PRIVATE "'+(sdk/'include').as_posix()+'")\ntarget_link_libraries(data_client PRIVATE "'+(sdk/'lib/NeonForge.Core.lib').as_posix()+'")\n')
        for command in (['cmake','-S',str(project),'-B',str(project/'build'),'-A','x64'],['cmake','--build',str(project/'build'),'--config','Release']):
            built=subprocess.run(command,capture_output=True,timeout=120)
            self.assertEqual(built.returncode,0,built.stdout+built.stderr)
        target=project/'build/Release';shutil.copy2(sdk/'runtime/NeonForge.Core.dll',target/'NeonForge.Core.dll')
        check(target/'data_client.exe')

    def test_extracted_sdk_inline_math_values(self):
        result=package_sdk.build_distributions(SOURCE,BUILD,self.root/'dist')
        with zipfile.ZipFile(self.root/'dist'/result['sdk']['name']) as archive:archive.extractall(self.root/'data-sdk')
        sdk=next((self.root/'data-sdk').iterdir())
        def check(binary):
            run=subprocess.run([str(binary)],cwd=sdk,capture_output=True,timeout=30)
            self.assertEqual(run.returncode,0,run.stderr)
            self.assertEqual(json.loads(run.stdout)['vector3'],[2,4,6])
        check(sdk/'runtime/nf_math_values_example.exe')
        project=self.root/'data-client';project.mkdir()
        (project/'CMakeLists.txt').write_text('cmake_minimum_required(VERSION 3.25)\nproject(MathClient LANGUAGES C)\nset(CMAKE_C_STANDARD 11)\nadd_executable(data_client "'+(sdk/'examples/native/math_values.c').as_posix()+'")\ntarget_include_directories(data_client PRIVATE "'+(sdk/'include').as_posix()+'")\ntarget_link_libraries(data_client PRIVATE "'+(sdk/'lib/NeonForge.Core.lib').as_posix()+'")\n')
        for command in (['cmake','-S',str(project),'-B',str(project/'build'),'-A','x64'],['cmake','--build',str(project/'build'),'--config','Release']):
            built=subprocess.run(command,capture_output=True,timeout=120)
            self.assertEqual(built.returncode,0,built.stdout+built.stderr)
        target=project/'build/Release';shutil.copy2(sdk/'runtime/NeonForge.Core.dll',target/'NeonForge.Core.dll')
        check(target/'data_client.exe')

    def test_extracted_sdk_recoverable_settings_migration(self):
        result=package_sdk.build_distributions(SOURCE,BUILD,self.root/'dist')
        with zipfile.ZipFile(self.root/'dist'/result['sdk']['name']) as archive:archive.extractall(self.root/'migration-sdk')
        sdk=next((self.root/'migration-sdk').iterdir())
        settings=self.root/'preferences.json';settings.write_text('{"schema_version":1,"old":7,"custom":"original-kept-value"}')
        migrated=subprocess.run([sys.executable,str(sdk/'tools/forge.py'),'migrate-settings',str(settings),'--from-version','1','--to-version','2','--renames','{"old":"new"}'],capture_output=True,timeout=20)
        self.assertEqual(migrated.returncode,0,migrated.stderr)
        self.assertEqual(json.loads(migrated.stdout),{'migrated':True,'schema_version':2})
        self.assertEqual(json.loads(settings.read_bytes())['custom'],'original-kept-value')
        recovered=subprocess.run([sys.executable,str(sdk/'tools/forge.py'),'recover-settings','--root',str(self.root)],capture_output=True,timeout=20)
        self.assertEqual(recovered.returncode,0,recovered.stderr)
        self.assertEqual(json.loads(recovered.stdout)['recovered'],0)
    def test_extracted_sdk_generated_authoring_routes(self):
        result=package_sdk.build_distributions(SOURCE,BUILD,self.root/'dist')
        with zipfile.ZipFile(self.root/'dist'/result['sdk']['name']) as archive:archive.extractall(self.root/'authoring-sdk')
        sdk=next((self.root/'authoring-sdk').iterdir())
        def run(command,**kwargs):
            result=subprocess.run(list(map(str,command)),capture_output=True,timeout=90,**kwargs)
            self.assertEqual(result.returncode,0,result.stderr.decode(errors='replace'))
            return result
        for kind in ('lua','data','resources','compiler','console'):
            project=self.root/('generated-'+kind)
            identifier='example.'+'x'*110 if kind=='console' else 'example.generated.'+kind
            name='界'*80 if kind=='console' else 'Original authoring example'
            run([sys.executable,sdk/'tools/forge.py','new',project,'--kind',kind,'--id',identifier,'--name',name])
            if kind=='lua':
                mods=self.root/'lua-mods';mods.mkdir();shutil.move(str(project),str(mods/'original'))
                data=self.root/'lua-data'
                report=json.loads(run([sdk/'runtime/neonforge.exe','run',mods,data,'--ticks','3']).stdout)
                self.assertEqual(report['started'],1)
                self.assertEqual(json.loads((data/'settings/example.generated.lua/result.json').read_bytes())['answer'],42)
            elif kind=='data':
                report=json.loads(run([sdk/'runtime/nf_data.exe','checkpoint',project/'data.json']).stdout)
                self.assertEqual(report['state']['records']['Examples.Generated']['fields']['answer']['value'],'42')
                self.assertFalse(report['state']['game_tested'])
            elif kind=='resources':
                report=json.loads(run([sdk/'runtime/nf_resources.exe','plan',project/'resources.json']).stdout)
                self.assertEqual(report['resources']['original/generated.nf']['fields']['label']['value'],'Original authoring example')
            elif kind=='compiler':
                artifact=self.root/'generated.nfc'
                run([sys.executable,sdk/'tools/compiler_workspace.py','build',project/'workspace.json',self.root/'cache','--output',artifact])
                self.assertTrue(json.loads(run([sdk/'runtime/nf_compiler.exe','verify',artifact]).stdout)['valid'])
            else:self.assertTrue(json.loads(run([sdk/'runtime/nf_console.exe','check',project/'console.json']).stdout)['valid'])

    def test_extracted_sdk_support_projection_uses_actual_host_report(self):
        result=package_sdk.build_distributions(SOURCE,BUILD,self.root/'dist')
        with zipfile.ZipFile(self.root/'dist'/result['sdk']['name']) as archive:archive.extractall(self.root/'support-sdk')
        sdk=next((self.root/'support-sdk').iterdir())
        host=subprocess.run([str(sdk/'runtime/neonforge.exe'),'run',str(sdk/'examples/mods'),str(self.root/'support-data')],capture_output=True,timeout=30)
        self.assertEqual(host.returncode,0,host.stderr)
        runtime=self.root/'runtime.json';runtime.write_bytes(host.stdout)
        run=subprocess.run([sys.executable,str(sdk/'tools/support_report.py'),str(sdk),'--runtime-report',str(runtime)],capture_output=True,timeout=30)
        self.assertEqual(run.returncode,0,run.stderr)
        report=json.loads(run.stdout)
        self.assertEqual(report['sdk_integrity']['status'],'match')
        self.assertTrue(report['runtime']['matches_sdk_version'])
        self.assertEqual(report['runtime']['counts']['started'],'2')
        self.assertNotIn(str(self.root).encode(),run.stdout)
        self.assertNotIn(b'load_order',run.stdout)

    def test_extracted_package_profiles_and_recovery_tools(self):
        result = package_sdk.build_distributions(SOURCE, BUILD, self.root / 'dist')
        with zipfile.ZipFile(self.root / 'dist' / result['sdk']['name']) as archive:
            archive.extractall(self.root / 'profile-sdk')
        sdk = next((self.root / 'profile-sdk').iterdir())
        store=self.root/'managed';store.mkdir()
        package=self.root/'original.zip'
        with zipfile.ZipFile(package,'w') as archive:
            archive.writestr('manifest.json',json.dumps(dict(id='example.profile',name='Original profile',version='1.0.0',api=1,entry='plugin.dll')))
            archive.writestr('plugin.dll',b'original offline payload')
        def run(*args):
            result=subprocess.run([sys.executable,str(sdk/'tools/forge.py'),*map(str,args),'--root',str(store)],capture_output=True,timeout=30,cwd=sdk)
            self.assertEqual(result.returncode,0,result.stderr)
            return json.loads(result.stdout)
        self.assertTrue(run('profile-create','testing')['created'])
        self.assertEqual(run('profile-select','testing')['selected'],'testing')
        self.assertEqual(run('install',package)['profile'],'testing')
        payload=store/'neonforge/profiles/testing/mods/example.profile/plugin.dll'
        self.assertEqual(payload.read_bytes(),b'original offline payload')
        self.assertEqual(run('recover')['recovered'],0)
        self.assertEqual(run('profiles')['selected'],'testing')
        self.assertEqual(run('uninstall','example.profile')['removed'],2)
        self.assertFalse(payload.exists())

    def test_extracted_sdk_console_project_commands_and_preview(self):
        result = package_sdk.build_distributions(SOURCE, BUILD, self.root / 'dist')
        with zipfile.ZipFile(self.root / 'dist' / result['sdk']['name']) as archive:
            archive.extractall(self.root / 'console-sdk')
        sdk = next((self.root / 'console-sdk').iterdir())
        binary = sdk / 'runtime/nf_console.exe'
        project = sdk / 'examples/console/original-workbench.json'
        self.assertTrue(binary.is_file() and project.is_file())
        for mode in ('check', 'describe', 'preview'):
            run = subprocess.run([str(binary), mode, str(project)], cwd=sdk, capture_output=True, timeout=20)
            self.assertEqual(run.returncode, 0, run.stderr)
            if mode == 'preview':
                self.assertIn(b"connect-src 'none'", run.stdout)
            else:
                self.assertFalse(json.loads(run.stdout)['game_tested'])
        run = subprocess.run([str(binary), 'run', str(project)], input=b'{"op":"key","code":"Backslash","pressed":true}\n', cwd=sdk, capture_output=True, timeout=20)
        self.assertEqual(run.returncode, 0, run.stderr)
        self.assertTrue(json.loads(run.stdout)['result']['menu_open'])

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix='nf-distribution-', dir=BUILD)
        self.root = Path(self.temp.name)

    def tearDown(self):
        self.temp.cleanup()

    def test_extracted_sdk_runs_and_hashes_match(self):
        result = package_sdk.build_distributions(SOURCE, BUILD, self.root / 'dist')
        archive = self.root / 'dist' / result['sdk']['name']
        with zipfile.ZipFile(archive) as z:
            self.assertIsNone(z.testzip())
            z.extractall(self.root / 'extracted')
        sdk = next((self.root / 'extracted').iterdir())
        for line in (sdk / 'SHA256SUMS.txt').read_text().splitlines():
            digest, name = line.split('  ', 1)
            self.assertEqual(hashlib.sha256((sdk / name).read_bytes()).hexdigest(), digest)
        run = subprocess.run([str(sdk / 'runtime/neonforge.exe'), 'run', str(sdk / 'examples/mods'), str(sdk / 'data'), '--ticks', '3'], capture_output=True, text=True, encoding='utf-8', timeout=30)
        self.assertEqual(run.returncode, 0, run.stderr)
        self.assertEqual(json.loads(run.stdout)['started'], 2)
        self.assertEqual(json.loads((sdk / 'data/settings/org.neonforge.consumer/result.json').read_text())['answer'], 42)
        with zipfile.ZipFile(self.root / 'dist' / result['source']['name']) as source:
            paths = source.namelist()
            self.assertTrue(any(name.endswith('/src/kernel.cpp') for name in paths))
            self.assertFalse(any(name.split('/',1)[-1].startswith(('build-','build/','data/')) or name.endswith('PROGRESS.md') for name in paths))

    def test_extracted_sdk_benchmark_uses_the_packaged_runtime(self):
        result = package_sdk.build_distributions(SOURCE, BUILD, self.root / 'dist')
        with zipfile.ZipFile(self.root / 'dist' / result['sdk']['name']) as archive:
            archive.extractall(self.root / 'extracted')
        sdk = next((self.root / 'extracted').iterdir())
        self.assertTrue((sdk / 'tools/nf_benchmark.exe').exists(), 'SDK benchmark binary missing')
        self.assertTrue((sdk / 'tools/benchmark.py').exists(), 'SDK benchmark runner missing')
        command = [sys.executable, str(sdk / 'tools/benchmark.py'), '--executable', str(sdk / 'tools/nf_benchmark.exe'), '--runtime', str(sdk / 'runtime/NeonForge.Core.dll'), '--iterations', '64', '--samples', '3', '--output', str(self.root / 'report.json')]
        run = subprocess.run(command, capture_output=True, text=True, timeout=45)
        self.assertEqual(run.returncode, 0, run.stderr + run.stdout)
        report = json.loads((self.root / 'report.json').read_text())
        self.assertEqual(len(report['cases']), 9)
        self.assertEqual(report['artifacts']['runtime_sha256'], hashlib.sha256((sdk / 'runtime/NeonForge.Core.dll').read_bytes()).hexdigest())

    def test_extracted_typed_c_demo_runs_and_persists_its_result(self):
        result=package_sdk.build_distributions(SOURCE,BUILD,self.root/'dist')
        with zipfile.ZipFile(self.root/'dist'/result['sdk']['name']) as archive:
            archive.extractall(self.root/'extracted')
        sdk=next((self.root/'extracted').iterdir())
        demo=sdk/'runtime/nf_typed_example.exe'
        self.assertTrue(demo.exists(),'typed C demo binary missing from SDK')
        self.assertTrue((sdk/'include/neonforge/typed.h').exists())
        self.assertTrue((sdk/'lib/NeonForge.Core.lib').read_bytes().startswith(b'!<arch>\n'))
        run=subprocess.run([str(demo)],cwd=sdk,capture_output=True,text=True,timeout=30)
        self.assertEqual(run.returncode,0,run.stderr+run.stdout)
        self.assertEqual(json.loads(run.stdout)['answer'],42)
        saved=sdk/'data/typed-demo/settings/org.neonforge.typed.consumer/result.json'
        self.assertEqual(json.loads(saved.read_text())['answer'],42)
        project=self.root/'typed-source'
        project.mkdir()
        (project/'CMakeLists.txt').write_text('cmake_minimum_required(VERSION 3.25)\nproject(TypedExample LANGUAGES C)\nadd_executable(typed "'+(sdk/'examples/native/typed_calls.c').as_posix()+'")\ntarget_include_directories(typed PRIVATE "'+(sdk/'include').as_posix()+'")\ntarget_link_libraries(typed PRIVATE "'+(sdk/'lib/NeonForge.Core.lib').as_posix()+'")\n')
        for command in [
            ['cmake','-S',str(project),'-B',str(project/'build'),'-A','x64'],
            ['cmake','--build',str(project/'build'),'--config','Release'],
        ]:
            built=subprocess.run(command,capture_output=True,text=True,timeout=120)
            self.assertEqual(built.returncode,0,built.stdout+built.stderr)
        executable=project/'build/Release/typed.exe'
        shutil.copy2(sdk/'runtime/NeonForge.Core.dll',executable.parent/'NeonForge.Core.dll')
        run=subprocess.run([str(executable)],cwd=project,capture_output=True,text=True,timeout=30)
        self.assertEqual(run.returncode,0,run.stdout+run.stderr)
        self.assertEqual(json.loads(run.stdout)['answer'],42)

    def test_extracted_sdk_compiler_checks_original_sources_without_writing_them(self):
        result = package_sdk.build_distributions(SOURCE, BUILD, self.root / 'dist')
        with zipfile.ZipFile(self.root / 'dist' / result['sdk']['name']) as archive:
            archive.extractall(self.root / 'extracted')
        sdk = next((self.root / 'extracted').iterdir())
        binary = sdk / 'runtime/nf_compiler.exe'
        example = sdk / 'examples/compiler/original-project.json'
        original = example.read_bytes()
        run = subprocess.run([str(binary), 'compile', str(example)], capture_output=True, timeout=30)
        self.assertEqual(run.returncode, 0, run.stderr)
        plan = json.loads(run.stdout)
        self.assertFalse(plan['engine_adapter_ready'])
        self.assertFalse(plan['game_tested'])
        self.assertEqual([module['name'] for module in plan['modules']], ['demo.main', 'demo.math'])
        checked = subprocess.run([str(binary), 'check', str(example)], capture_output=True, timeout=30)
        self.assertEqual(checked.returncode, 0, checked.stderr)
        self.assertEqual(json.loads(checked.stdout)['cache_key'], plan['cache_key'])
        project = json.loads(original)
        project['files'][0]['source'] = 'module demo.main; fn broken()->i64{return true;}'
        failed = subprocess.run([str(binary), 'compile', '-'], input=json.dumps(project).encode(), capture_output=True, timeout=30)
        self.assertEqual(failed.returncode, 1)
        self.assertFalse(failed.stdout)
        self.assertEqual(json.loads(failed.stderr)['code'], 'type')
        self.assertEqual(example.read_bytes(), original)

        tool = sdk / 'tools/compiler_cache.py'
        self.assertTrue(tool.is_file(), 'compiler cache tool missing from SDK')
        command = [sys.executable, str(tool), 'build', str(example), str(self.root / 'compiler-cache'), '--output', str(self.root / 'example.nfc')]
        for expected_hit in (False, True):
            cached = subprocess.run(command, capture_output=True, timeout=30)
            self.assertEqual(cached.returncode, 0, cached.stderr)
            self.assertEqual(json.loads(cached.stdout)['cache_hit'], expected_hit)
        artifact = self.root / 'example.nfc'
        verified = subprocess.run([str(binary), 'verify', str(artifact)], capture_output=True, timeout=30)
        self.assertEqual(verified.returncode, 0, verified.stderr)
        self.assertEqual(json.loads(verified.stdout)['cache_key'], plan['cache_key'])
        self.assertEqual(example.read_bytes(), original)

        workspace = sdk / 'examples/compiler/files/workspace.json'
        source = sdk / 'examples/compiler/files/src/main.nfs'
        original_source = source.read_bytes()
        file_build = subprocess.run([sys.executable, str(sdk / 'tools/compiler_workspace.py'), 'build', str(workspace), str(self.root / 'workspace-cache'), '--output', str(self.root / 'workspace.nfc')], capture_output=True, timeout=30)
        self.assertEqual(file_build.returncode, 0, file_build.stderr)
        self.assertEqual(json.loads(file_build.stdout)['status'], 'built')
        self.assertEqual(source.read_bytes(), original_source)

    def test_source_export_excludes_private_and_build_files(self):
        root = self.root / 'source'
        for name in ['src/owned.cpp', 'LICENSE', 'build/private.cpp', 'data/save.json', 'PROGRESS.md', 'game-file-inventory.csv', 'tools/__pycache__/secret.pyc', '.github/private-key', 'src/.nf-settings/private.cpp', 'tools/.nf-settings/private.py', 'examples/.nf-settings/private.json']:
            path = root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text('fixture')
        selected = [p.relative_to(root).as_posix() for p in package_sdk.source_files(root)]
        self.assertEqual(selected, ['LICENSE', 'src/owned.cpp'])

    def test_extracted_bootstrap_surrogate_and_recompiled_client(self):
        result = package_sdk.build_distributions(SOURCE, BUILD, self.root / 'dist')
        with zipfile.ZipFile(self.root / 'dist' / result['sdk']['name']) as archive:
            archive.extractall(self.root / 'extracted')
        sdk = next((self.root / 'extracted').iterdir())
        self.assertTrue((sdk / 'lib/NeonForge.Bootstrap.lib').read_bytes().startswith(b'!<arch>\n'))
        def exercise(binary, cwd):
            identity = subprocess.run([str(binary), '--identity'], cwd=cwd, capture_output=True, timeout=20)
            self.assertEqual(identity.returncode, 0, identity.stderr)
            expected = hashlib.sha256(binary.read_bytes()).hexdigest()
            self.assertEqual(json.loads(identity.stdout)['image_sha256'], expected)
            run = subprocess.run([str(binary), '--expected-sha256', expected], cwd=cwd, capture_output=True, timeout=20)
            self.assertEqual(run.returncode, 0, run.stderr)
            report = json.loads(run.stdout)
            self.assertEqual(report['events'], '3')
            self.assertTrue(report['hook_restored'] and report['runtime_released'])
            self.assertFalse(report['game_tested'])
        exercise(sdk / 'runtime/nf_bootstrap_harness.exe', sdk)
        project = self.root / 'bootstrap-client'
        project.mkdir()
        (project / 'CMakeLists.txt').write_text('cmake_minimum_required(VERSION 3.25)\nproject(BootstrapClient LANGUAGES CXX)\nset(CMAKE_CXX_STANDARD 20)\nadd_executable(surrogate "' + (sdk / 'examples/native/bootstrap_harness.cpp').as_posix() + '")\ntarget_include_directories(surrogate PRIVATE "' + (sdk / 'include').as_posix() + '")\n')
        for command in (['cmake', '-S', str(project), '-B', str(project / 'build'), '-A', 'x64'], ['cmake', '--build', str(project / 'build'), '--config', 'Release']):
            built = subprocess.run(command, capture_output=True, text=True, timeout=120)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
        binary = project / 'build/Release/surrogate.exe'
        for library in ('NeonForge.Core.dll', 'NeonForge.Bootstrap.dll'):
            shutil.copy2(sdk / 'runtime' / library, binary.parent / library)
        exercise(binary, project)

    def test_extracted_sdk_worker_jobs_and_recompiled_c_client(self):
        result = package_sdk.build_distributions(SOURCE, BUILD, self.root / 'dist')
        with zipfile.ZipFile(self.root / 'dist' / result['sdk']['name']) as archive:
            archive.extractall(self.root / 'extracted')
        sdk = next((self.root / 'extracted').iterdir())
        self.assertTrue((sdk / 'include/neonforge/jobs.h').is_file())
        def exercise(executable, directory):
            run = subprocess.run([str(executable)], cwd=directory, capture_output=True, text=True, timeout=15)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            value = json.loads(run.stdout)
            self.assertEqual(value['answer'], 42)
            self.assertTrue(value['work_off_thread'] and value['completion_on_main_thread'])
            self.assertFalse(value['game_tested'])
        exercise(sdk / 'runtime/nf_jobs_example.exe', sdk)
        project = self.root / 'jobs-client'
        project.mkdir()
        (project / 'CMakeLists.txt').write_text('cmake_minimum_required(VERSION 3.25)\nproject(WorkerClient LANGUAGES C)\nset(CMAKE_C_STANDARD 11)\nadd_executable(worker "' + (sdk / 'examples/native/worker_jobs.c').as_posix() + '")\ntarget_include_directories(worker PRIVATE "' + (sdk / 'include').as_posix() + '")\ntarget_link_libraries(worker PRIVATE "' + (sdk / 'lib/NeonForge.Core.lib').as_posix() + '")\n')
        for command in (['cmake', '-S', str(project), '-B', str(project / 'build'), '-A', 'x64'], ['cmake', '--build', str(project / 'build'), '--config', 'Release']):
            built = subprocess.run(command, capture_output=True, text=True, timeout=120)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
        binary = project / 'build/Release/worker.exe'
        shutil.copy2(sdk / 'runtime/NeonForge.Core.dll', binary.parent / 'NeonForge.Core.dll')
        exercise(binary, project)

    def test_extracted_sdk_data_demo_has_exact_values_and_provenance(self):
        result=package_sdk.build_distributions(SOURCE,BUILD,self.root/'dist')
        with zipfile.ZipFile(self.root/'dist'/result['sdk']['name']) as archive:
            archive.extractall(self.root/'extracted')
        sdk=next((self.root/'extracted').iterdir())
        binary=sdk/'runtime/nf_data.exe'
        self.assertTrue(binary.is_file(),'offline data CLI missing from SDK')
        project=sdk/'examples/data/original-items.json'
        run=subprocess.run([str(binary),'apply',str(project)],capture_output=True,text=True,timeout=30)
        self.assertEqual(run.returncode,0,run.stdout+run.stderr)
        snapshot=json.loads(run.stdout)
        self.assertEqual(snapshot['revision'],'3')
        self.assertFalse(snapshot['engine_adapter_ready'])
        self.assertEqual(snapshot['records']['Items.Custom']['fields']['identity']['value'],'18446744073709551615')
        self.assertEqual(snapshot['records']['Items.Custom']['fields']['damage']['value'],'42')
        preview=subprocess.run([str(binary),'plan',str(project)],capture_output=True,text=True,timeout=30)
        self.assertEqual(preview.returncode,0,preview.stderr)
        overwrites=json.loads(preview.stdout)['transactions'][2]['overwrites']
        self.assertEqual(overwrites,[dict(record='Items.Custom',field='damage',previous_owner='org.neonforge.data.custom',owner='org.neonforge.data.balance',action='set')])

    def test_extracted_sdk_reusable_template_checkpoint_round_trip(self):
        result=package_sdk.build_distributions(SOURCE,BUILD,self.root/'dist')
        with zipfile.ZipFile(self.root/'dist'/result['sdk']['name']) as archive:
            archive.extractall(self.root/'extracted')
        sdk=next((self.root/'extracted').iterdir())
        binary=sdk/'runtime/nf_data.exe'
        project=sdk/'examples/data/reusable-items.json'
        run=subprocess.run([str(binary),'checkpoint',str(project)],capture_output=True,text=True,timeout=30)
        self.assertEqual(run.returncode,0,run.stderr)
        checkpoint=json.loads(run.stdout)
        self.assertEqual(checkpoint['state']['records']['Items.Second']['fields']['id']['value'],'18446744073709551615')
        saved=self.root/'checkpoint.json';saved.write_text(run.stdout,encoding='utf-8')
        restore=subprocess.run([str(binary),'restore',str(saved)],capture_output=True,text=True,timeout=30)
        self.assertEqual(restore.returncode,0,restore.stderr)
        self.assertEqual(json.loads(restore.stdout),checkpoint['state'])
        reload=subprocess.run([str(binary),'reload',str(saved),str(project)],capture_output=True,text=True,timeout=30)
        self.assertEqual(reload.returncode,0,reload.stderr)
        self.assertFalse(json.loads(reload.stdout)['changed'])

    def test_extracted_sdk_durable_data_tool_has_its_native_validator(self):
        result=package_sdk.build_distributions(SOURCE,BUILD,self.root/'dist')
        with zipfile.ZipFile(self.root/'dist'/result['sdk']['name']) as archive:
            archive.extractall(self.root/'extracted')
        sdk=next((self.root/'extracted').iterdir())
        tool=sdk/'tools/data_store.py';project=sdk/'examples/data/reusable-items.json';store=self.root/'owned-store'
        self.assertTrue((sdk/'tools/windows_files.py').is_file())
        saved=subprocess.run([sys.executable,str(tool),'save',str(project),str(store)],capture_output=True,text=True,encoding='utf-8',timeout=30)
        self.assertEqual(saved.returncode,0,saved.stderr)
        self.assertEqual(json.loads(saved.stdout)['generation'],'1')
        loaded=subprocess.run([sys.executable,str(tool),'load',str(store)],capture_output=True,text=True,encoding='utf-8',timeout=30)
        self.assertEqual(loaded.returncode,0,loaded.stderr)
        self.assertEqual(json.loads(loaded.stdout)['state']['records']['Items.First']['fields']['id']['value'],'18446744073709551615')

    def test_extracted_sdk_native_resource_composer(self):
        result=package_sdk.build_distributions(SOURCE,BUILD,self.root/'dist')
        with zipfile.ZipFile(self.root/'dist'/result['sdk']['name']) as archive:
            archive.extractall(self.root/'extracted')
        sdk=next((self.root/'extracted').iterdir())
        binary=sdk/'runtime/nf_resources.exe'
        self.assertTrue(binary.is_file(),'native resource composer missing from SDK')
        project=sdk/'examples/resources/original-packages.json'
        self.assertTrue(project.is_file(),'original resource project missing from SDK')
        run=subprocess.run([str(binary),'plan',str(project)],capture_output=True,text=True,encoding='utf-8',timeout=30)
        self.assertEqual(run.returncode,0,run.stderr)
        plan=json.loads(run.stdout)
        self.assertEqual(plan['localization']['selected']['Greeting']['text'],'Welcome')
        self.assertEqual(plan['appearances']['original.body']['selected']['resource'],'original/slim.nf')
        self.assertFalse(plan['engine_adapter_ready'])

    def test_extracted_sdk_audit_runs_without_modifying_fixture(self):
        result=package_sdk.build_distributions(SOURCE,BUILD,self.root/'dist')
        with zipfile.ZipFile(self.root/'dist'/result['sdk']['name']) as archive:
            archive.extractall(self.root/'extracted')
        sdk=next((self.root/'extracted').iterdir())
        self.assertTrue((sdk/'tools/game_audit.py').is_file(),'documented audit tool missing from SDK')
        game=self.root/'game';game.mkdir();(game/'original.bin').write_bytes(b'original')
        output=self.root/'audit.json'
        run=subprocess.run([sys.executable,str(sdk/'tools/game_audit.py'),str(game),'--output',str(output)],capture_output=True,text=True,timeout=30)
        self.assertEqual(run.returncode,0,run.stdout+run.stderr)
        self.assertEqual(json.loads(output.read_text())['files_hashed'],1)
        self.assertEqual((game/'original.bin').read_bytes(),b'original')

    def test_extracted_sdk_runs_original_lua_mods_and_retains_notices(self):
        result = package_sdk.build_distributions(SOURCE, BUILD, self.root / 'dist')
        with zipfile.ZipFile(self.root / 'dist' / result['sdk']['name']) as archive:
            archive.extractall(self.root / 'extracted')
        sdk = next((self.root / 'extracted').iterdir())
        run = subprocess.run([str(sdk / 'runtime/neonforge.exe'), 'run', str(sdk / 'examples/scripts'), str(sdk / 'script-data'), '--ticks', '3'], capture_output=True, text=True, timeout=30)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertEqual(json.loads(run.stdout)['started'], 2)
        self.assertEqual(json.loads((sdk / 'script-data/settings/org.neonforge.lua.consumer/result.json').read_text())['answer'], 42)
        self.assertTrue((sdk / 'THIRD_PARTY_NOTICES.md').is_file())
        self.assertTrue((sdk / 'third_party/lua/LICENSE.txt').is_file())
        with zipfile.ZipFile(self.root / 'dist' / result['source']['name']) as archive:
            self.assertTrue(any(name.endswith('/third_party/lua/lvm.c') for name in archive.namelist()))

    def test_same_inputs_produce_identical_archives(self):
        first = package_sdk.build_distributions(SOURCE, BUILD, self.root / 'one')
        second = package_sdk.build_distributions(SOURCE, BUILD, self.root / 'two')
        for key in ['source', 'sdk']:
            self.assertEqual(first[key]['sha256'], second[key]['sha256'])

    def test_missing_or_changed_upstream_source_cannot_be_packaged(self):
        source = self.root / 'altered-source'
        for path in package_sdk.source_files(SOURCE):
            target = source / path.relative_to(SOURCE)
            target.parent.mkdir(parents=True,exist_ok=True)
            shutil.copy2(path,target)
        header = source / 'third_party/lua/lua.h'
        original = header.read_bytes()
        for change in ['missing','modified']:
            if change == 'missing': header.unlink()
            else: header.write_bytes(original+b'\n/* modified */\n')
            output = self.root / ('rejected-'+change)
            with self.assertRaises(package_sdk.PackageError):
                package_sdk.build_distributions(source,BUILD,output)
            self.assertFalse(output.exists())

    def test_missing_binary_cannot_produce_a_partial_distribution(self):
        incomplete = self.root / 'incomplete'
        incomplete.mkdir()
        shutil.copy2(BUILD / 'neonforge.exe', incomplete / 'neonforge.exe')
        out = self.root / 'must-not-exist'
        with self.assertRaises(package_sdk.PackageError):
            package_sdk.build_distributions(SOURCE, incomplete, out)
        self.assertFalse(out.exists())

    def test_generated_mod_builds_against_the_extracted_sdk_root(self):
        result = package_sdk.build_distributions(SOURCE, BUILD, self.root / 'dist')
        with zipfile.ZipFile(self.root / 'dist' / result['sdk']['name']) as archive:
            archive.extractall(self.root / 'sdk')
        sdk = next((self.root / 'sdk').iterdir())
        self.assertTrue((sdk / 'include/neonforge/api.h').is_file(), 'documented SDK root must contain include/neonforge/api.h')
        mods = self.root / 'mods'
        project = mods / 'generated'
        commands = [
            [sys.executable, str(sdk / 'tools/forge.py'), 'new', str(project), '--id', 'com.test.generated', '--name', 'Extracted SDK Example'],
            ['cmake', '-S', str(project), '-B', str(self.root / 'b'), '-A', 'x64', '-DNEONFORGE_SDK=' + str(sdk)],
            ['cmake', '--build', str(self.root / 'b'), '--config', 'Release'],
        ]
        for command in commands:
            run = subprocess.run(command, capture_output=True, text=True, encoding='utf-8', errors='replace', timeout=120)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        shutil.copy2(self.root / 'b/Release/plugin.dll', project / 'plugin.dll')
        run = subprocess.run([str(sdk / 'runtime/neonforge.exe'), 'run', str(mods), str(self.root / 'generated-data')], capture_output=True, text=True, encoding='utf-8', timeout=30)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertEqual(json.loads(run.stdout)['started'], 1)
        self.assertEqual(json.loads((self.root/'generated-data/settings/com.test.generated/result.json').read_bytes())['answer'],42)

    def test_source_directory_junction_cannot_export_external_sentinel(self):
        source = self.root / 'source'
        source.mkdir()
        external = self.root / 'private'
        external.mkdir()
        (external / 'sentinel.md').write_text('private fixture; must never be exported')
        link = source / 'docs'
        create = subprocess.run(['cmd', '/d', '/c', 'mklink', '/J', str(link), str(external)], capture_output=True, text=True, errors='replace')
        self.assertEqual(create.returncode, 0, create.stdout + create.stderr)
        with self.assertRaises(package_sdk.PackageError):
            package_sdk.source_files(source)


if __name__ == '__main__':
    unittest.main()
