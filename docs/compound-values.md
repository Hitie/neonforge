# Structured native and Lua values

`NF_VALUE_DATA` carries the original [data value](data-model.md) descriptor through the existing native function boundary. It uses `nf_value.as.text` for at most 1 MiB of UTF-8 JSON. The `nf_value`, signature and API table layouts remain unchanged. Before using kind 7, native clients must query `nf.values.data` version 1 and verify `implemented`. Older runtimes can expose typed ABI 1 without supporting this capability. Primitive `nf.values` version 1 behavior remains available.

The descriptor supports Boolean, exact signed/unsigned integers, float64, string, name, identifier, resource path, localization key, enum, vector2/3/4, quaternion, color and nested typed arrays. Integer descriptors encode full-width integers as canonical decimal strings. Arrays declare their element descriptor, including enum domains and nested array types. Every element must match it. Unknown fields, malformed UTF-8/JSON, duplicate JSON keys, nonfinite numbers, invalid paths, wrong component counts and incompatible array elements are rejected. Arrays are limited to 4096 elements and 16 type levels; parser nodes and value structure are bounded separately.

## Native calls

Register argument/result kind `NF_VALUE_DATA`. Set `struct_size`, `kind` and `as.text` on each value. Inputs remain borrowed until invocation returns. The runtime validates descriptors before entering a callback, validates returned descriptors and copies successful results while the provider is still executing. A malformed native result returns `NF_E_CALLBACK`; it creates no result token. A signature's `data` kind accepts any valid descriptor. Providers must check the descriptor's specific type/domain when their function requires one.

`value_convert` supports validated same-kind borrowing for data values. It does not coerce primitive values or convert data to ordinary UTF-8. Validation/allocation failures leave the output unchanged. Successful result reads use the existing two-call buffer protocol: required size includes one terminating NUL, while `as.text.size` excludes it. Result bytes preserve the provider's validated JSON representation and survive provider removal. They count against the shared 16 MiB retained-payload budget and are released with the result or its owning context.

Run `runtime/nf_data_values_example.exe` from the SDK. The original C11 example registers an array echo, passes a typed vector array, closes the provider and reads the caller-owned result. Build it from an MSVC x64 developer prompt at the SDK root:

```bat
cl /nologo /std:c11 /W4 /MD /Iinclude examples\native\data_values.c lib\NeonForge.Core.lib /Fe:runtime\data_values.exe
runtime\data_values.exe
```

## Lua values

```lua
nf.export('example.vector.echo', 'data', {'data'}, function(value)
    assert(nf.data_table(value).type == 'vector3')
    return value
end)
local point = nf.data_value({type='vector3', value={1, 2, 3}})
local result = nf.call('example.vector.echo', point)
assert(nf.data_table(result).value[3] == 3)
local largest = nf.data_value({type='u64', value='18446744073709551615'})
local list = nf.data_value({type='array', element={type='vector3'}, value={point}})
local encoded = nf.data_json(list)
local restored = nf.data_value(encoded)
```

`nf.data_value` accepts a descriptor table, encoded descriptor JSON or an existing data value. It validates, canonicalizes constructor input and copies into immutable Lua-owned userdata. Native return values preserve their validated JSON representation. `nf.data_json` returns its encoded JSON; `nf.data_table` creates an independent mutable descriptor table. Changing an input/output table never changes an existing value. Typed calls accept data userdata, not an ordinary table or JSON string. `nf.signature` reports the new kind as `data`.

For table input, signed integers accept Lua integers or decimal strings. Unsigned integers and identifiers accept nonnegative Lua integers, decimal strings or `nf.u64` values. Table output preserves these fields as decimal strings. Float/vector components reject nonfinite values and integer-to-float precision loss. Component and element tables must be dense sequences with no extra keys. Empty arrays use `{}` for `value`; cyclic/deep descriptors, unknown fields and excessive conversion work are refused. Nested array elements may be descriptor tables or existing data values.

Lua userdata and output tables count against the script memory quota. Conversion also uses bounded temporary native JSON trees; that temporary storage is outside the Lua allocator's counter. Failure during result allocation releases the native result. Unloading the mod releases its functions, pending callbacks and remaining Lua values.

This transport serializes and validates descriptors. It is suitable for sharing owned structured values; it does not expose engine pointers, engine RTTI, object lifetimes or live database access. Serialization adds work compared with primitive calls. No zero-copy, game-performance or cross-framework speed claim is established.
