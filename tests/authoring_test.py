"""Original project templates and publication of new project directories."""
from pathlib import Path
import json
import os
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
import authoring


class AuthoringTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(prefix='nf-author-',dir=Path.cwd())
        self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name)

    def test_all_routes_are_original_and_metadata_has_no_absolute_path(self):
        for kind in ('native','lua','data','resources','compiler','console'):
            folder=self.root/kind
            result=authoring.scaffold(folder,'example.original','Original "project" 世界',kind)
            self.assertEqual(result['kind'],kind)
            self.assertNotIn(str(self.root),json.dumps(result))
            metadata=json.loads((folder/'project.json').read_bytes())
            self.assertEqual(metadata['id'],'example.original')
            self.assertEqual(metadata['name'],'Original "project" 世界')
            self.assertTrue((folder/'README.md').is_file())
            self.assertEqual(set(result['files']),{p.relative_to(folder).as_posix() for p in folder.rglob('*') if p.is_file()})
        manifest=json.loads((self.root/'lua/manifest.json').read_bytes())
        self.assertEqual(manifest['entry'],'init.lua')
        self.assertIn(b'example.original',(self.root/'native/src/plugin.c').read_bytes())

    def test_invalid_input_cannot_create_a_project(self):
        for identifier,name,kind in [('bad','Name','native'),('example.valid','bad\nname','native'),('example.valid','Name','unknown'),('example.valid','\ud800','lua')]:
            target=self.root/'missing'
            with self.assertRaises(authoring.AuthoringError):authoring.scaffold(target,identifier,name,kind)
            self.assertFalse(target.exists())
        target=self.root/'existing';target.mkdir();(target/'keep').write_bytes(b'original')
        with self.assertRaises(authoring.AuthoringError):authoring.scaffold(target,'example.valid','Name','lua')
        self.assertEqual((target/'keep').read_bytes(),b'original')

    def test_failure_does_not_publish_partial_destination(self):
        def fail(stage):
            if stage=='file:1':raise OSError('original fixture failure')
        with patch.object(authoring,'_fault',side_effect=fail):
            with self.assertRaises(authoring.AuthoringError):authoring.scaffold(self.root/'new','example.valid','Name','native')
        self.assertFalse((self.root/'new').exists())
        self.assertEqual(len(list(self.root.glob('.nf-project-*'))),1)

    def test_console_template_respects_console_schema_limits_for_long_mod_names(self):
        folder=self.root/'console'
        authoring.scaffold(folder,'example.'+'x'*110,'界'*80,'console')
        config=json.loads((folder/'console.json').read_bytes())
        self.assertLessEqual(len(config['title'].encode()),128)
        self.assertLessEqual(len(config['settings'][0]['id']),96)

    def test_destination_appearing_during_publication_is_preserved(self):
        target=self.root/'new'
        def race(stage):
            if stage=='before-publish':target.mkdir();(target/'keep').write_bytes(b'other work')
        with patch.object(authoring,'_fault',side_effect=race):
            with self.assertRaises(authoring.AuthoringError):authoring.scaffold(target,'example.valid','Name')
        self.assertEqual((target/'keep').read_bytes(),b'other work')
        self.assertFalse((target/'manifest.json').exists())

    def test_linked_parent_cannot_receive_a_generated_project(self):
        outside=self.root/'outside';outside.mkdir();link=self.root/'linked'
        result=subprocess.run(['cmd','/d','/c','mklink','/J',str(link),str(outside)],capture_output=True,creationflags=subprocess.CREATE_NO_WINDOW)
        self.assertEqual(result.returncode,0,result.stderr)
        try:
            with self.assertRaises(authoring.AuthoringError):authoring.scaffold(link/'new','example.valid','Name')
            self.assertEqual(list(outside.iterdir()),[])
        finally:os.rmdir(link)


if __name__=='__main__':unittest.main()
