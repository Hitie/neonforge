local math_helpers = require('helpers')
nf.export('demo.lua.add', 'i64', {'i64', 'i64'}, math_helpers.add)
nf.export('demo.lua.echo', 'u64', {'u64'}, function(value) return value end)

nf.export('demo.lua.data', 'data', {'data'}, function(value) return value end)
nf.export('demo.lua.vector', 'vector3', {'vector3'}, function(value) return value end)
