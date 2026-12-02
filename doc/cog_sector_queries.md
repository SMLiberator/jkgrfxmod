# Geometric sector queries

- `IsInSector(position, sectorId)` returns 1 if the point is inside the specified current-world sector, otherwise 0.
- `FirstSectorAtPos(position)` and `NextSectorAtPos(previousSectorId)` iterate matching sectors, returning -1 when exhausted. Sector ID 0 is valid.

All three use live inward-facing surface planes, including noncollidable surfaces and adjoins. Points on a shared boundary may match more than one sector; a distance tolerance of 0.00001 JKU absorbs small rounding errors. Authored BOUNDBOX and COLLIDEBOX shortcuts are intentionally omitted while validating geometric parity. The native collision and WARP behavior is unchanged. The test assumes convex sectors with valid planar faces and normals.
