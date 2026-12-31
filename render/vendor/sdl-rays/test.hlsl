struct V { float4 p : SV_Position; };
V vs_main(uint i : SV_VertexID) { V o; o.p = float4((i & 1) * 4.0 - 1.0, (i >> 1) * 4.0 - 1.0, 0, 1); return o; }
ByteAddressBuffer plain : register(t0, space2);
RaytracingAccelerationStructure scene : register(t1, space2);
float4 fs_main(V i) : SV_Target0 {
    RayDesc r; r.Origin = float3(i.p.xy / 8.0, -5); r.Direction = float3(0, 0, 1); r.TMin = 0; r.TMax = 100;
    RayQuery<RAY_FLAG_NONE> q;
    q.TraceRayInline(scene, RAY_FLAG_NONE, 0xff, r);
    q.Proceed();
    if (q.CommittedStatus() != COMMITTED_TRIANGLE_HIT) return float4(0, 0, plain.Load(0) / 255.0, 1);
    return float4(q.CommittedInstanceID() / 255.0, (q.CommittedPrimitiveIndex() + 1) / 255.0, q.CommittedRayT() / 255.0, 1);
}
