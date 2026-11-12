"""Original offline project templates with checked, non-replacing publication."""
from contextlib import ExitStack
import hashlib
import json
from pathlib import Path
import re
import uuid
import windows_files as files

KINDS = ('native','lua','data','resources','compiler','console')


class AuthoringError(RuntimeError):
    pass


def _fault(stage):
    pass


def _json(value):
    return (json.dumps(value,ensure_ascii=False,indent=2,allow_nan=False)+'\n').encode('utf-8')


def templates(mod_id, name, kind):
    output={'project.json':_json({'format':1,'id':mod_id,'name':name,'kind':kind})}
    commands={
        'native':'cmake -S . -B build -A x64 -DNEONFORGE_SDK=<SDK>\ncmake --build build --config Release\n',
        'lua':'<SDK>/runtime/neonforge.exe run <parent-containing-this-project> <data-directory> --ticks 3\n',
        'data':'<SDK>/runtime/nf_data.exe plan data.json\n<SDK>/runtime/nf_data.exe checkpoint data.json\n',
        'resources':'<SDK>/runtime/nf_resources.exe plan resources.json\n',
        'compiler':'python <SDK>/tools/compiler_workspace.py build workspace.json compiler-cache --output example.nfc\n',
        'console':'<SDK>/runtime/nf_console.exe check console.json\n<SDK>/runtime/nf_console.exe preview console.json\n',
    }
    output['README.md']=('''# NEONFORGE %s project

Original offline starter. Commands below use <SDK> for the extracted SDK root.

```
%s```

Native projects place the built plugin.dll beside manifest.json before loading.
Native and Lua examples write result.json under their owned settings namespace.
Data, resources, compiler and console projects are standalone authoring inputs;
they do not have a loadable game entry. No game services are enabled here.
See the SDK docs/authoring.md for complete setup and migration guidance.
'''%(kind,commands[kind])).encode()
    if kind in ('native','lua'):
        output['manifest.json']=_json({'id':mod_id,'name':name,'version':'0.1.0','api':1,
            'entry':'plugin.dll' if kind=='native' else 'init.lua',
            'capabilities':[{'name':'nf.core' if kind=='native' else 'nf.script.lua','version':1,'required':True}]})
    if kind=='native':
        output['src/plugin.c']=('''#include <neonforge/api.h>
#include <string.h>
static nf_str text(const char *s) { nf_str v = {s, strlen(s)}; return v; }
__declspec(dllexport) nf_status NF_CALL nf_plugin_query(nf_plugin_info *out)
{
    if (!out || out->struct_size != sizeof(*out)) return NF_E_ABI;
    out->abi_version = 1; out->id = text("%s");
    out->version_major = 0; out->version_minor = 1; out->version_patch = 0;
    return NF_OK;
}
__declspec(dllexport) nf_status NF_CALL nf_plugin_start(const nf_api *api, nf_runtime *runtime,
                                                      nf_context context, nf_plugin_lifecycle *out)
{
    nf_status status;
    if (!api || api->struct_size != sizeof(*api) || api->abi_version != 1 ||
        !out || out->struct_size != sizeof(*out)) return NF_E_ABI;
    status = api->settings_write(runtime, context, text("result"),
                                 text("{\\"schema_version\\":1,\\"answer\\":42}"));
    if (status != NF_OK) return status;
    return api->log(runtime, context, 1, text("Original native example completed"));
}
'''%mod_id).encode()
        output['CMakeLists.txt']=b'''cmake_minimum_required(VERSION 3.25)
project(NeonForgeMod LANGUAGES C)
if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "Windows x64 is required")
endif()
if(NOT NEONFORGE_SDK)
  message(FATAL_ERROR "Set NEONFORGE_SDK to the extracted SDK directory")
endif()
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
add_library(plugin SHARED src/plugin.c)
target_include_directories(plugin PRIVATE "${NEONFORGE_SDK}/include")
set_target_properties(plugin PROPERTIES PREFIX "")
if(MSVC)
  target_compile_options(plugin PRIVATE /W4 /utf-8 /guard:cf)
  target_link_options(plugin PRIVATE /guard:cf /CETCOMPAT)
endif()
'''
    elif kind=='lua':
        output['helpers.lua']=b'return { twice = function(value) return value * 2 end }\n'
        output['init.lua']=b'''local helpers = require('helpers')
nf.on('nf.host.ready', function()
    nf.defer(function()
        assert(helpers.twice(21) == 42)
        nf.settings_write('result', '{"schema_version":1,"answer":42}')
        nf.log('Original Lua example completed')
    end)
end)
'''
    elif kind=='data':
        output['data.json']=_json({'format':1,'schemas':{'Example':{'fields':{'answer':{'type':'u64','required':True}}}},'transactions':[{'owner':mod_id,'operations':[
            {'op':'create','record':'Examples.Generated','type':'Example'},
            {'op':'set','record':'Examples.Generated','field':'answer','value':{'type':'u64','value':'42'}}]}]})
    elif kind=='resources':
        output['resources.json']=_json({'format':1,'locale':'en-us','fallback_locale':'en-us','context':{},
            'types':{'Text':{'fields':{'label':{'type':'string','required':True}}}},
            'packages':[{'id':mod_id,'version':'0.1.0','resources':{'original/generated.nf':{
                'type':'Text','fields':{'label':{'type':'string','value':name}}}}}]})
    elif kind=='compiler':
        output['workspace.json']=_json({'format':1,'files':['src/main.nfs']})
        output['src/main.nfs']=b'module example.main;\nfn answer()->i64 { return 21 * 2; }\n'
    else:
        output['console.json']=_json({'format':1,'title':name.encode('utf-8')[:128].decode('utf-8',errors='ignore'),'settings':[
            {'id':'example.enabled','label':'Example enabled','type':'boolean','default':True}],
            'actions':[{'id':'core.menu','label':'Toggle menu','scope':'global','binding':'Backslash'}]})
    return output


def _parent(path):
    missing=[];current=path
    while not current.exists():missing.append(current);current=current.parent
    with files.anchor(current):pass
    for directory in reversed(missing):
        with files.anchor(directory.parent):directory.mkdir(exist_ok=True)
        with files.anchor(directory):pass


def scaffold(destination, mod_id, name, kind='native'):
    try:
        if not isinstance(mod_id,str) or len(mod_id)>128 or not re.fullmatch(r'[a-z][a-z0-9-]*(?:\.[a-z][a-z0-9-]*)+',mod_id):
            raise AuthoringError('invalid mod ID')
        if kind not in KINDS:raise AuthoringError('unsupported project kind')
        if not isinstance(name,str) or not name or len(name.encode('utf-8'))>256 or any(ord(c)<32 or ord(c)==127 for c in name):
            raise AuthoringError('invalid display name')
        destination=files.absolute(destination)
        if destination.exists():raise AuthoringError('project destination already exists')
        payload=templates(mod_id,name,kind)
        stage=destination.parent/('.nf-project-'+uuid.uuid4().hex)
        for relative in payload:files.absolute(stage/relative)
        _parent(destination.parent)
        with files.anchor(destination.parent):
            stage.mkdir()
            with files.pinned_directory(stage) as root:
                with ExitStack() as stack:
                    directories={stage}
                    for relative in payload:
                        path=Path(relative)
                        for parent in path.parents:
                            if str(parent)!='.':directories.add(stage/parent)
                    for directory in sorted(directories-{stage},key=lambda p:len(p.parts)):
                        directory.mkdir()
                        stack.enter_context(files.pinned_directory(directory))
                    for index,(relative,data) in enumerate(payload.items()):
                        files.create(stage/relative,data)
                        _fault('file:'+str(index))
                    for directory in directories:
                        expected={p.relative_to(directory).parts[0] for p in
                                  [*(stage/name for name in payload),*directories] if p!=directory and p.is_relative_to(directory)}
                        if {p.name for p in directory.iterdir()}!=expected:
                            raise AuthoringError('unexpected staged project content')
                    for relative,data in payload.items():
                        with files._stream(stage/relative,0x80000000,1,3,'rb') as source:
                            if source.read(1048577)!=data:raise AuthoringError('staged project changed')
                    _fault('before-publish')
                files.move(root,destination,replace=False)
        return {'id':mod_id,'kind':kind,'files':sorted(payload),'game_tested':False}
    except (OSError,UnicodeError,files.FileError,ValueError) as error:
        if isinstance(error,AuthoringError):raise
        raise AuthoringError('project could not be published; existing work preserved') from error
