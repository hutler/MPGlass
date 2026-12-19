// Fresnel reflectance for two air/glass interfaces. The cube is sampled by
// the material graph, so surface orientation also works on rotating shards.
float3 n = normalize(SurfaceNormal);
float3 v = normalize(EyeDir);
float cosine = saturate(abs(dot(n, v)));
float f0 = (IOR - 1.0) / max(IOR + 1.0, 0.001);
f0 *= f0;
float f = f0 + (1.0 - f0) * pow(1.0 - cosine, 5.0);
float reflectance = saturate(Gain * (2.0 * f / (1.0 + f)));
float3 r = reflect(-v,n);
// Neutral studio fallback for projects without a reflection probe.
float3 sky = lerp(float3(.025,.037,.046),float3(.45,.54,.60),saturate(r.z+.26));
float strip = 1.0 - smoothstep(.015,.042,abs(r.z-.39));
float3 env = lerp(sky + strip * 1.9, Environment, saturate(UseProbe));
// Convert absorption plus reflected radiance to straight-alpha blending.
float absorb = 1.0 - exp(-Density * .42 / max(.3,cosine));
float coverage = saturate(reflectance + (1.0-reflectance) * absorb);
float3 radiance = reflectance * env + (1.0-reflectance) * absorb * Tint * .31;
return float4(radiance/max(coverage,.0001),coverage);
