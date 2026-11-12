# Inline math values

Query `nf.values.math` version 1 before using the inline math kinds. They extend the existing typed ABI 1 without changing `nf_value` (24 bytes), its union (16 bytes), signatures or function table layouts on Windows x64. Existing primitive and [structured data](compound-values.md) kinds remain available.

| Kind | Union member | Representation |
| --- | --- | --- |
| `NF_VALUE_VECTOR2` | `as.vector2` | Two finite float32 components, `x/y` |
| `NF_VALUE_VECTOR3` | `as.vector3` | Three finite float32 components, `x/y/z` |
| `NF_VALUE_VECTOR4` | `as.vector4` | Four finite float32 components, `x/y/z/w` |
| `NF_VALUE_QUATERNION` | `as.quaternion` | Four finite float32 components, `x/y/z/w` |
| `NF_VALUE_COLOR` | `as.color` | Four unsigned byte channels, `r/g/b/a` |

Set `struct_size`, `kind` and the matching union member. Invocation requires exact declared kinds. Vector4 and quaternion are distinct kinds. NaN/infinity are rejected; quaternion normalization, coordinate conventions and color-space interpretation belong to the consuming function. Conversion supports validated same-kind copies without implicit conversion to data descriptors or other math kinds.

Results are copied inline and survive provider removal. `result_read` reports zero required buffer bytes and returns the components directly in `nf_value`; no serialized payload buffer is needed. Normal result ownership, context/thread rules and result-count limits apply. Inline values contribute zero retained payload bytes. Function/result bookkeeping and Lua userdata can still allocate; this is not an allocation-free call API.

Run `runtime/nf_math_values_example.exe` from the SDK. Its original C11 example negotiates the capability, doubles a vector through a registered function, closes the provider and reads `[2,4,6]` from the caller-owned result. Compile it from an MSVC x64 developer prompt at the SDK root:

```bat
cl /nologo /std:c11 /W4 /MD /Iinclude examples\native\math_values.c lib\NeonForge.Core.lib /Fe:runtime\math_values.exe
runtime\math_values.exe
```

## Lua

```lua
nf.export('example.point.echo', 'vector3', {'vector3'}, function(value)
    return value
end)
local point = nf.vector3(1, 2, 3)
local result = nf.call('example.point.echo', point)
assert(result.kind == 'vector3' and result.z == 3)
local x, y, z = nf.components(result)
assert(x == 1 and y == 2 and z == 3)
```

Constructors are `nf.vector2(x,y)`, `nf.vector3(x,y,z)`, `nf.vector4(x,y,z,w)`, `nf.quaternion(x,y,z,w)` and `nf.color(r,g,b,a)`. They require the exact argument count and numeric components. Float32 constructors round explicitly, including underflow to zero, and reject nonfinite/out-of-range input. Lua integers convert directly to float32 to avoid an intermediate float64 rounding step. Color channels must be integral numbers from 0 to 255.

Values are immutable userdata. Read coordinates/channels and `.kind`; unknown properties or writes fail. `nf.components` returns two, three or four Lua numbers as separate results, without creating a descriptor table. Equal kinds compare component values; vector4 and quaternion remain unequal even with identical components. Typed signatures use `vector2`, `vector3`, `vector4`, `quaternion` and `color`. A mod using them declares required manifest capability `nf.values.math` version 1.

Use inline math for fixed float32 values. Use structured data descriptors when full float64 components, enum domains or nested typed arrays are needed. Conversion between these representations is explicit. Neither representation establishes an engine memory layout, live engine access or object lifetime.

The Lua benchmark includes `script.math_call`: a preconstructed vector3 passes through a checked echo and its `z` property contributes to a verified sum. `script.data_call` performs the equivalent small numeric echo through descriptor validation/copying and an independent table conversion. The payload precision and conversion work differ. Every sample verifies results and resource cleanup; raw timings describe these workloads only. No game FPS or external-framework superiority follows from them. Use the optional `reverse` argument to run benchmark cases in the opposite order.
