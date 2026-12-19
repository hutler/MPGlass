// The immutable position buffer already holds the floor pose.
// Undo that pose during flight, then the regular static materials can take over.
float duration = SpeedZTime.y;
float age = max(0.0, GameSeconds - Launch - LocalYDelay.y);
if (age >= duration) return float3(0,0,0);
float3 v = float3(SpeedXY, SpeedZTime.x);
float2 d = dot(SpeedXY,SpeedXY) > 0.0001 ? normalize(SpeedXY) : float2(1,0);
float3 rest = float3(d * LocalXZ.x + float2(d.y,-d.x) * LocalXZ.y, LocalYDelay.x);
float3 p = float3(LocalXZ.x, LocalYDelay.x, LocalXZ.y);
float3 base = p + 2.0 * cross(Qxyz, cross(Qxyz, p) + Qw*p);
// All vertices of one shard share the same velocity, spin and time of impact.
float3 a = v.zxy + float3(42,-67,24);
float3 axis = a * rsqrt(max(dot(a,a),0.00001));
float spin = clamp(3.0 + length(v)*0.042,4.0,15.0);
float s, c;
sincos(age*spin, s, c);
float3 rotated = base*c + cross(axis,base)*s + axis*dot(axis,base)*(1.0-c);
float3 travel = (age-duration) * (v - float3(0,0,490.0*(age+duration)));
return travel + rotated - rest;
