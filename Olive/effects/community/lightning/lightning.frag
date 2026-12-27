#version 110

// Animated lightning bolt between two normalized points, composited over the source.
uniform sampler2D tex;
uniform vec2 resolution;
uniform float time;
varying vec2 vTexCoord;

uniform float originx;
uniform float originy;
uniform float targetx;
uniform float targety;
uniform float branchwidth;
uniform float detail;
uniform float flicker;
uniform float glow;
uniform vec3 lightningcolor;

float hash(float n) {
	return fract(sin(n * 127.1 + 311.7) * 43758.5453);
}

float segment_distance(vec2 p, vec2 a, vec2 b) {
	vec2 ab = b - a;
	float t = clamp(dot(p - a, ab) / max(dot(ab, ab), 0.000001), 0.0, 1.0);
	return length(p - (a + t * ab));
}

void main(void) {
	vec4 base = texture2D(tex, vTexCoord);
	vec2 start = vec2(originx, originy);
	vec2 finish = vec2(targetx, targety);
	vec2 aspect = vec2(resolution.x / max(resolution.y, 1.0), 1.0);
	vec2 axis = (finish - start) * aspect;
	float axis_length = max(length(axis), 0.0001);
	vec2 direction = axis / axis_length;
	vec2 normal = vec2(-direction.y, direction.x);
	vec2 p = (vTexCoord - start) * aspect;
	vec2 a = vec2(0.0);
	float bolt = 1000.0;
	float branch = 1000.0;
	float pulse = 0.72 + 0.28 * sin(time * 37.0 + hash(floor(time * 11.0)) * 6.2831853);
	pulse = mix(pulse, 0.0, clamp(flicker, 0.0, 1.0) * (1.0 - step(0.28, hash(floor(time * 19.0)))));

	for (int i = 1; i <= 18; i++) {
		float fi = float(i);
		float amount = min(fi / max(detail, 2.0), 1.0);
		float displacement = (hash(fi + floor(time * 13.0)) - 0.5) * 0.18 * axis_length;
		vec2 b = axis * amount + normal * displacement * sin(amount * 3.14159265);
		bolt = min(bolt, segment_distance(p, a, b));

		float branch_start = 0.18 + 0.13 * hash(fi * 3.7);
		float branch_end = branch_start + 0.09 + 0.16 * hash(fi * 8.1);
		float branch_side = (hash(fi * 12.4) - 0.5) * 0.55;
		if (amount > branch_start && amount < branch_end) {
			vec2 ba = axis * branch_start + normal * (0.18 * axis_length * sin(branch_start * 3.14159265)
				+ branch_side * axis_length);
			vec2 bb = axis * branch_end + normal * (0.18 * axis_length * sin(branch_end * 3.14159265)
				+ branch_side * axis_length * 1.4);
			branch = min(branch, segment_distance(p, ba, bb));
		}
		a = b;
	}

	vec2 end = axis;
	bolt = min(bolt, segment_distance(p, a, end));
	float width = max(branchwidth, 0.001);
	float core = 1.0 - smoothstep(width * 0.35, width, bolt);
	float branches = 1.0 - smoothstep(width * 0.4, width * 1.4, branch);
	float halo = exp(-bolt / (width * 9.0));
	float energy = (core + branches * 0.55 + halo * glow * 0.28) * pulse;
	vec3 bolt_color = mix(lightningcolor, vec3(1.0), core * 0.75);
	gl_FragColor = vec4(base.rgb + bolt_color * energy,
		max(base.a, clamp(core + branches + halo * glow * 0.2, 0.0, 1.0)));
}
