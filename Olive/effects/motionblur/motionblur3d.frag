#version 120

/*
  3D Transform motion blur accumulation pass.

  Runs on the clip after its 3D projection, in sequence space. Each shutter
  sample has a projective homography that maps the output screen coordinate
  back to where the same image content sits in the current transformed result.
  Sampling the transformed result this way follows the full 3D motion,
  including rotation and perspective, instead of smearing the source plane.

  The texture is premultiplied, so averaging RGB and A is correct. Samples
  that fall outside the frame or at a collapsed projection contribute
  transparency, which gives the blurred edge the correct partial alpha.
*/

#define MAX_SAMPLES 64

uniform sampler2D tex;

uniform int mbCount;
uniform vec3 mbRow0[MAX_SAMPLES];
uniform vec3 mbRow1[MAX_SAMPLES];
uniform vec3 mbRow2[MAX_SAMPLES];

varying vec2 vTexCoord;

void main(void) {
  if (mbCount < 1) {
    gl_FragColor = texture2D(tex, vTexCoord);
    return;
  }

  vec3 p = vec3(vTexCoord, 1.0);
  vec4 sum = vec4(0.0);
  float weight = 0.0;

  for (int i = 0; i < MAX_SAMPLES; i++) {
    if (i >= mbCount) break;

    vec3 q = vec3(dot(mbRow0[i], p), dot(mbRow1[i], p), dot(mbRow2[i], p));
    weight += 1.0;

    if (abs(q.z) > 1e-6) {
      vec2 uv = q.xy / q.z;
      if (uv.x >= 0.0 && uv.x <= 1.0 && uv.y >= 0.0 && uv.y <= 1.0) {
        sum += texture2D(tex, uv);
      }
    }
  }

  gl_FragColor = sum / max(weight, 1.0);
}
