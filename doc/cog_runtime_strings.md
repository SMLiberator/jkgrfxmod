# Runtime COG strings and compiler labels

The matching JKGM(5) executable receives a signature-checked runtime patch from the renderer. No new executable, COG grammar, or runtime symbol type is required.

- The compiler label table contains 65,536 entries (65,535 usable); local symbols remain limited to 256.
- `jkGetConcatString()` snapshots the current JK concatenation buffer without clearing or changing it.
- `GetUniString(id)` resolves the same `COG_%05d` key and fallback as `jkStringConcatUniString()`, without changing the concatenation buffer.
- Both verbs return a native string value. Assignment and nested calls to native string consumers work without additional local symbols for the returned value. Existing literals and the special live buffer reference are unchanged.

```cog
jkStringClear();
jkStringConcatAsciiString("Edward");
name = jkGetConcatString();
jkStringClear();
Print(name);
Print(GetUniString(1200));
```

Strings use the native narrow-character conversion (code units above 255 become '?'), with a 128-character limit matching the concatenation system. Identical runtime results are interned for the lifetime of the process; the pool holds at most 65,536 unique nonempty values and returns an empty string if exhausted.

Runtime snapshots are serialized by content within the existing 2,048-byte COG-state payload, not as process pointers. Identical values in a message share one serialized copy. If a COG's ordinary state plus strings exceeds the payload capacity, excess strings restore empty and the renderer logs a warning. Saves/network peers using runtime strings need matching patched builds; unmodified legacy strings retain native serialization behavior. The runtime patch does not deduplicate authored string literals or change compiled symbol ordering.
