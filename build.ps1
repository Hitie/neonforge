param([string]$BuildDir='build-direct',[switch]$SkipTests,[string]$Python='')
$ErrorActionPreference='Stop'
$pythonArgs=@()
if($Python){$pythonExe=$Python}else{
  $launcher=Get-Command py.exe -ErrorAction SilentlyContinue
  if(-not $launcher){throw 'Python 3 is required for SDK checks. Pass -Python with its executable path.'}
  $pythonExe=$launcher.Source;$pythonArgs=@('-3')
}
$vsRoot='C:\Program Files\Microsoft Visual Studio\18\Community'
$toolRoot=Get-ChildItem -LiteralPath (Join-Path $vsRoot 'VC\Tools\MSVC') -Directory | Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1
if(-not $toolRoot){throw 'An installed MSVC x64 toolchain is required.'}
$sdkRoot='C:\Program Files (x86)\Windows Kits\10'
$sdkVersion='10.0.26100.0'
$bin=Join-Path $toolRoot.FullName 'bin\Hostx64\x64'
$sdkBin=Join-Path $sdkRoot ('bin\'+$sdkVersion+'\x64')
$env:PATH=$bin+';'+$sdkBin+';'+$env:PATH
$env:INCLUDE=(Join-Path $toolRoot.FullName 'include')+';'+(Join-Path $sdkRoot ('Include\'+$sdkVersion+'\ucrt'))+';'+(Join-Path $sdkRoot ('Include\'+$sdkVersion+'\shared'))+';'+(Join-Path $sdkRoot ('Include\'+$sdkVersion+'\um'))
$env:LIB=(Join-Path $toolRoot.FullName 'lib\x64')+';'+(Join-Path $sdkRoot ('Lib\'+$sdkVersion+'\ucrt\x64'))+';'+(Join-Path $sdkRoot ('Lib\'+$sdkVersion+'\um\x64'))
$env:LINK='/guard:cf /CETCOMPAT'
$dest=Join-Path $PSScriptRoot $BuildDir
New-Item -ItemType Directory -Path $dest -Force | Out-Null
Push-Location $dest
try {
  $common=@('/nologo','/std:c++20','/EHsc','/W4','/permissive-','/utf-8','/MD','/O2','/guard:cf',('/I'+$PSScriptRoot+'\src'),('/I'+$PSScriptRoot+'\include'),('/I'+$PSScriptRoot+'\third_party\lua'))
  $ccommon=@($common | Where-Object { $_ -ne '/std:c++20' })
  & $pythonExe @pythonArgs ($PSScriptRoot+'\tools\verify_dependencies.py')
  if($LASTEXITCODE){exit $LASTEXITCODE}
  $luaSources=@(Get-ChildItem -LiteralPath ($PSScriptRoot+'\third_party\lua') -Filter '*.c' | Where-Object { $_.Name -notin @('lua.c','luac.c') })
  $luaCommon=@($common | Where-Object { $_ -ne '/W4' })
  & ($bin+'\cl.exe') @luaCommon '/W0' '/TP' '/c' @($luaSources.FullName)
  if($LASTEXITCODE){exit $LASTEXITCODE}
  $luaObjects=@($luaSources | ForEach-Object { $_.BaseName+'.obj' })
  & ($bin+'\lib.exe') '/nologo' '/OUT:nf_lua.lib' @luaObjects
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common '/c' ($PSScriptRoot+'\src\script_host.cpp') ($PSScriptRoot+'\src\script_data.cpp') ($PSScriptRoot+'\src\script_math.cpp')
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common ($PSScriptRoot+'\src\json.cpp') ($PSScriptRoot+'\src\manifest.cpp') ($PSScriptRoot+'\tests\package_tests.cpp') '/Fe:nf_package_tests.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common '/experimental:deterministic' ('/pathmap:'+$dest+'=.') '/c' ($PSScriptRoot+'\src\image_model.cpp') ($PSScriptRoot+'\src\image_unwind.cpp') ($PSScriptRoot+'\src\image_linkage.cpp')
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\lib.exe') '/nologo' '/OUT:NeonForge.Image.lib' 'image_model.obj' 'image_unwind.obj' 'image_linkage.obj'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common ($PSScriptRoot+'\src\image_cli.cpp') ($PSScriptRoot+'\src\image_file.cpp') ($PSScriptRoot+'\src\image_contract.cpp') 'NeonForge.Image.lib' 'json.obj' 'bcrypt.lib' '/Fe:nf_image.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common ($PSScriptRoot+'\tests\image_contract_tests.cpp') 'image_file.obj' 'image_contract.obj' 'NeonForge.Image.lib' 'json.obj' 'bcrypt.lib' '/Fe:nf_image_contract_tests.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common ($PSScriptRoot+'\tests\image_tests.cpp') 'NeonForge.Image.lib' '/Fe:nf_image_tests.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common ($PSScriptRoot+'\tests\unwind_tests.cpp') 'NeonForge.Image.lib' '/Fe:nf_unwind_tests.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common ($PSScriptRoot+'\tests\linkage_tests.cpp') 'NeonForge.Image.lib' '/Fe:nf_linkage_tests.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common '/LD' ($PSScriptRoot+'\tests\image_fixture.cpp') '/Fe:nf_image_fixture.dll' '/link' ('/DEF:'+$PSScriptRoot+'\tests\image_fixture.def')
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common '/c' ($PSScriptRoot+'\src\developer_model.cpp') ($PSScriptRoot+'\src\developer_preview.cpp')
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common ($PSScriptRoot+'\tests\developer_tests.cpp') 'developer_model.obj' 'developer_preview.obj' 'json.obj' '/Fe:nf_developer_tests.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common ($PSScriptRoot+'\src\developer_cli.cpp') 'developer_model.obj' 'developer_preview.obj' 'json.obj' '/Fe:nf_console.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common '/c' ($PSScriptRoot+'\src\data_values.cpp') ($PSScriptRoot+'\src\data_model.cpp') ($PSScriptRoot+'\src\data_project.cpp') ($PSScriptRoot+'\src\data_authoring.cpp') ($PSScriptRoot+'\src\data_session.cpp')
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common ($PSScriptRoot+'\tests\data_tests.cpp') 'data_values.obj' 'data_model.obj' 'data_project.obj' 'data_authoring.obj' 'data_session.obj' 'json.obj' 'manifest.obj' '/Fe:nf_data_tests.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common ($PSScriptRoot+'\src\data_cli.cpp') 'data_values.obj' 'data_model.obj' 'data_project.obj' 'data_authoring.obj' 'data_session.obj' 'json.obj' 'manifest.obj' '/Fe:nf_data.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common '/c' ($PSScriptRoot+'\src\resource_model.cpp') ($PSScriptRoot+'\src\resource_hash.cpp') ($PSScriptRoot+'\src\resource_session.cpp')
  if($LASTEXITCODE){exit $LASTEXITCODE}
  $resourceObjects=@('resource_model.obj','resource_hash.obj','resource_session.obj','data_values.obj','data_model.obj','data_project.obj','data_authoring.obj','data_session.obj','json.obj','manifest.obj','bcrypt.lib')
  & ($bin+'\cl.exe') @common ($PSScriptRoot+'\tests\resource_tests.cpp') @resourceObjects '/Fe:nf_resource_tests.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common ($PSScriptRoot+'\src\resource_cli.cpp') @resourceObjects '/Fe:nf_resources.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common '/c' ($PSScriptRoot+'\src\compiler_parse.cpp') ($PSScriptRoot+'\src\compiler_check.cpp') ($PSScriptRoot+'\src\compiler_session.cpp') ($PSScriptRoot+'\src\compiler_artifact.cpp')
  if($LASTEXITCODE){exit $LASTEXITCODE}
  $compilerObjects=@('compiler_parse.obj','compiler_check.obj','compiler_session.obj','compiler_artifact.obj')+$resourceObjects
  & ($bin+'\cl.exe') @common ($PSScriptRoot+'\tests\compiler_tests.cpp') @compilerObjects '/Fe:nf_compiler_tests.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common ($PSScriptRoot+'\src\compiler_cli.cpp') @compilerObjects '/Fe:nf_compiler.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common ($PSScriptRoot+'\tests\model_qualification.cpp') @compilerObjects 'developer_model.obj' '/Fe:nf_model_qualification.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common '/LD' ($PSScriptRoot+'\src\exports.cpp') ($PSScriptRoot+'\src\kernel.cpp') ($PSScriptRoot+'\src\worker_pool.cpp') ($PSScriptRoot+'\src\json.cpp') ($PSScriptRoot+'\src\manifest.cpp') 'data_values.obj' '/Fe:NeonForge.Core.dll'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common '/LD' ($PSScriptRoot+'\src\bootstrap.cpp') 'resource_hash.obj' 'json.obj' 'NeonForge.Core.lib' 'bcrypt.lib' '/Fe:NeonForge.Bootstrap.dll'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common '/LD' ($PSScriptRoot+'\src\window_bootstrap.cpp') 'user32.lib' 'bcrypt.lib' 'advapi32.lib' '/Fe:NeonForge.Window.dll'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common ($PSScriptRoot+'\tests\window_host.cpp') 'user32.lib' '/Fe:nf_window_host.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common ($PSScriptRoot+'\tests\window_identity_cli.cpp') 'bcrypt.lib' '/Fe:nf_window_identity.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common '/LD' ($PSScriptRoot+'\tests\window_failing_core.cpp') '/Fe:nf_window_bad_core.dll'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common '/LD' '/DNF_FAIL_CONTEXT' ($PSScriptRoot+'\tests\window_failing_core.cpp') '/Fe:nf_window_failing_core.dll'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common '/LD' '/DNF_FAIL_CONTEXT' '/DNF_FAIL_DESTROY_ONCE' ($PSScriptRoot+'\tests\window_failing_core.cpp') '/Fe:nf_window_retained_core.dll'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common '/LD' '/DNF_FAIL_CONTEXT' '/DNF_PARTIAL_TABLE' ($PSScriptRoot+'\tests\window_failing_core.cpp') '/Fe:nf_window_partial_core.dll'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common ($PSScriptRoot+'\tests\bootstrap_tests.cpp') '/Fe:nf_bootstrap_tests.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common ($PSScriptRoot+'\examples\native\bootstrap_harness.cpp') '/Fe:nf_bootstrap_harness.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @ccommon '/std:c11' '/LD' ($PSScriptRoot+'\tests\jobs_plugin.c') '/Fe:nf_jobs_plugin.dll'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @ccommon '/std:c11' '/LD' ($PSScriptRoot+'\tests\jobs_orphan_plugin.c') 'NeonForge.Core.lib' '/Fe:nf_jobs_orphan_plugin.dll'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common ($PSScriptRoot+'\tests\jobs_tests.cpp') 'NeonForge.Core.lib' '/Fe:nf_jobs_tests.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common ($PSScriptRoot+'\tests\session_tests.cpp') 'NeonForge.Core.lib' '/Fe:nf_session_tests.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common ($PSScriptRoot+'\tests\script_session_tests.cpp') 'script_host.obj' 'script_data.obj' 'script_math.obj' 'data_values.obj' 'json.obj' 'manifest.obj' 'nf_lua.lib' 'NeonForge.Core.lib' '/Fe:nf_script_session_tests.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @ccommon '/std:c11' ($PSScriptRoot+'\examples\native\session_cycle.c') 'NeonForge.Core.lib' '/Fe:nf_session_example.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @ccommon '/std:c11' '/LD' ($PSScriptRoot+'\tests\session_plugin.c') 'NeonForge.Core.lib' '/Fe:nf_session_plugin.dll'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @ccommon '/std:c11' '/LD' '/DNF_SESSION_FAIL_START' ($PSScriptRoot+'\tests\session_plugin.c') 'NeonForge.Core.lib' '/Fe:nf_session_partial_plugin.dll'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @ccommon '/std:c11' '/LD' '/DNF_SESSION_HELD_WORKER' ($PSScriptRoot+'\tests\session_plugin.c') 'NeonForge.Core.lib' '/Fe:nf_session_held_plugin.dll'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @ccommon '/std:c11' ($PSScriptRoot+'\examples\native\worker_jobs.c') 'NeonForge.Core.lib' '/Fe:nf_jobs_example.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common ($PSScriptRoot+'\tests\kernel_tests.cpp') 'NeonForge.Core.lib' '/Fe:nf_kernel_tests.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common ($PSScriptRoot+'\tests\typed_tests.cpp') 'NeonForge.Core.lib' '/Fe:nf_typed_tests.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common ($PSScriptRoot+'\tests\runtime_longevity.cpp') 'NeonForge.Core.lib' '/Fe:nf_runtime_longevity.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @ccommon '/std:c11' ($PSScriptRoot+'\examples\native\typed_calls.c') 'NeonForge.Core.lib' '/Fe:nf_typed_example.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @ccommon '/std:c11' ($PSScriptRoot+'\examples\native\data_values.c') 'NeonForge.Core.lib' '/Fo:nf_data_values_example.obj' '/Fe:nf_data_values_example.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @ccommon '/std:c11' ($PSScriptRoot+'\examples\native\math_values.c') 'NeonForge.Core.lib' '/Fo:nf_math_values_example.obj' '/Fe:nf_math_values_example.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common ($PSScriptRoot+'\tests\event_routes_test.cpp') '/Fe:nf_event_routes_tests.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common '/DNF_BENCHMARK_RELEASE' ($PSScriptRoot+'\benchmarks\runtime_benchmark.cpp') ($PSScriptRoot+'\src\json.cpp') '/Fe:nf_benchmark.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common ($PSScriptRoot+'\tests\script_tests.cpp') 'script_host.obj' 'script_data.obj' 'script_math.obj' 'data_values.obj' 'json.obj' 'manifest.obj' 'nf_lua.lib' 'NeonForge.Core.lib' '/Fe:nf_script_tests.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common ($PSScriptRoot+'\benchmarks\script_benchmark.cpp') 'script_host.obj' 'script_data.obj' 'script_math.obj' 'data_values.obj' 'json.obj' 'manifest.obj' 'nf_lua.lib' 'NeonForge.Core.lib' '/Fe:nf_script_benchmark.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common ($PSScriptRoot+'\src\host.cpp') ($PSScriptRoot+'\src\json.cpp') ($PSScriptRoot+'\src\manifest.cpp') 'script_host.obj' 'script_data.obj' 'script_math.obj' 'data_values.obj' 'nf_lua.lib' '/Fe:neonforge.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @ccommon '/std:c11' '/LD' ($PSScriptRoot+'\examples\native\provider.c') '/Fe:nf_example.dll'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common '/LD' ($PSScriptRoot+'\examples\native\consumer.cpp') '/Fe:nf_consumer.dll'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @ccommon '/std:c11' '/LD' ($PSScriptRoot+'\tests\failing_plugin.c') '/Fe:nf_failing.dll'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common '/LD' ($PSScriptRoot+'\tests\noncancelling_runtime.cpp') '/Fe:nf_noncancelling_runtime.dll'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @ccommon '/std:c11' '/c' ($PSScriptRoot+'\tests\c_header_test.c')
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common ($PSScriptRoot+'\src\winmm_probe.cpp') ($PSScriptRoot+'\src\json.cpp') '/Fe:nf_winmm_probe.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  $generated=Join-Path $dest ('generated-'+[guid]::NewGuid().ToString('N'))
  & $pythonExe @pythonArgs ($PSScriptRoot+'\tools\forge.py') new $generated --id org.neonforge.generated --name 'Generated ABI Check' | Out-Null
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @ccommon '/std:c11' '/LD' (Join-Path $generated 'src\plugin.c') '/Fe:nf_generated.dll'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  & ($bin+'\cl.exe') @common ($PSScriptRoot+'\tests\plugin_abi_test.cpp') '/Fe:nf_plugin_abi_test.exe'
  if($LASTEXITCODE){exit $LASTEXITCODE}
  if(-not $SkipTests){
    & .\nf_image_tests.exe;if($LASTEXITCODE){exit $LASTEXITCODE}
    & .\nf_unwind_tests.exe;if($LASTEXITCODE){exit $LASTEXITCODE}
    & .\nf_linkage_tests.exe;if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\linkage_cli_test.py') $dest;if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\unwind_cli_test.py') $dest;if($LASTEXITCODE){exit $LASTEXITCODE}
    & .\nf_image_contract_tests.exe;if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\image_cli_test.py') $dest;if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\symbol_contract_test.py') $dest;if($LASTEXITCODE){exit $LASTEXITCODE}
    & .\nf_package_tests.exe;if($LASTEXITCODE){exit $LASTEXITCODE}
    & .\nf_data_tests.exe;if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\data_cli_test.py') $dest;if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\data_authoring_test.py') $dest;if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\data_store_test.py') $dest;if($LASTEXITCODE){exit $LASTEXITCODE}
    & .\nf_resource_tests.exe;if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\resource_cli_test.py') $dest;if($LASTEXITCODE){exit $LASTEXITCODE}
    & .\nf_compiler_tests.exe;if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\compiler_cli_test.py') $dest;if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\compiler_cache_test.py') $dest;if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\compiler_workspace_test.py') $dest;if($LASTEXITCODE){exit $LASTEXITCODE}
    & .\nf_kernel_tests.exe;if($LASTEXITCODE){exit $LASTEXITCODE}
    & .\nf_developer_tests.exe;if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\developer_cli_test.py') $dest;if($LASTEXITCODE){exit $LASTEXITCODE}
    $nodeExe=Get-Command node.exe -ErrorAction SilentlyContinue
    if($nodeExe){ & $nodeExe.Source ($PSScriptRoot+'\tests\developer_preview_test.js') $dest;if($LASTEXITCODE){exit $LASTEXITCODE} }
    & .\nf_bootstrap_tests.exe;if($LASTEXITCODE){exit $LASTEXITCODE}
    & .\nf_bootstrap_harness.exe;if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\bootstrap_cli_test.py') $dest;if($LASTEXITCODE){exit $LASTEXITCODE}
    & .\nf_jobs_tests.exe;if($LASTEXITCODE){exit $LASTEXITCODE}
    & .\nf_session_tests.exe;if($LASTEXITCODE){exit $LASTEXITCODE}
    & .\nf_script_session_tests.exe;if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\script_session_host_test.py') $dest;if($LASTEXITCODE){exit $LASTEXITCODE}
    & .\nf_session_example.exe;if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\session_host_test.py') $dest;if($LASTEXITCODE){exit $LASTEXITCODE}
    & .\nf_jobs_example.exe;if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\jobs_host_test.py') $dest;if($LASTEXITCODE){exit $LASTEXITCODE}
    & .\nf_script_tests.exe;if($LASTEXITCODE){exit $LASTEXITCODE}
    & .\nf_typed_tests.exe;if($LASTEXITCODE){exit $LASTEXITCODE}
    & .\nf_model_qualification.exe;if($LASTEXITCODE){exit $LASTEXITCODE}
    & .\nf_runtime_longevity.exe;if($LASTEXITCODE){exit $LASTEXITCODE}
    & .\nf_typed_example.exe;if($LASTEXITCODE){exit $LASTEXITCODE}
    & .\nf_data_values_example.exe;if($LASTEXITCODE){exit $LASTEXITCODE}
    & .\nf_math_values_example.exe;if($LASTEXITCODE){exit $LASTEXITCODE}
    & .\nf_event_routes_tests.exe;if($LASTEXITCODE){exit $LASTEXITCODE}
    & .\nf_plugin_abi_test.exe .\nf_example.dll .\nf_consumer.dll .\nf_generated.dll;if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\host_integration.py') $dest;if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\host_profile_test.py') $dest;if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\window_smoke_test.py') $dest;if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\window_control_test.py') $dest;if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\window_identity_test.py') $dest;if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\adapter_policy_test.py') $dest;if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\startup_benchmark_test.py') $dest;if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\script_integration.py') $dest;if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\script_quotas_test.py') $dest;if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\dependency_tests.py');if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\game_audit_test.py');if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\script_benchmark_test.py') $dest;if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\tool_tests.py');if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\authoring_test.py');if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\coverage_test.py');if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\support_report_test.py');if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\settings_migrations_test.py');if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\release_sdk_test.py') $dest;if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\package_recovery_test.py');if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\publication_test.py');if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\probe_test.py') $dest;if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\benchmark_test.py') $dest;if($LASTEXITCODE){exit $LASTEXITCODE}
    & $pythonExe @pythonArgs ($PSScriptRoot+'\tests\package_sdk_test.py') $dest;exit $LASTEXITCODE
  }
} finally { Pop-Location }
