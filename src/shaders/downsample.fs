#version 330

#ifdef FASTTAB_KWIN
in vec2 texcoord0;
#define fragTexCoord texcoord0
#else
in vec2 fragTexCoord;
in vec4 fragColor;
#endif

uniform sampler2D texture0;
uniform vec2 sourceSize;  // Original texture dimensions
uniform vec2 destSize;    // Rendered thumbnail dimensions

out vec4 finalColor;

void main() {
    // Calculate downscale ratio
    vec2 scale = sourceSize / destSize;

    // Number of samples per axis (clamped to 2-8 range)
    int samplesX = clamp(int(ceil(scale.x)), 2, 8);
    int samplesY = clamp(int(ceil(scale.y)), 2, 8);

#ifdef FASTTAB_KWIN
    // Only the top-left sourceSize pixels of the shared framebuffer are valid.
    vec2 texelSize = 1.0 / vec2(textureSize(texture0, 0));
    vec2 extent = (sourceSize - 0.5) * texelSize;
    vec2 lower = vec2(0.5 * texelSize.x, 1.0 - extent.y);
    vec2 upper = vec2(extent.x, 1.0 - 0.5 * texelSize.y);
#else
    vec2 texelSize = 1.0 / sourceSize;
#endif
    vec4 color = vec4(0.0);
    float totalSamples = float(samplesX * samplesY);

    // Calculate the area we need to sample (in texels)
    vec2 sampleArea = scale * texelSize;

    // Sample a grid centered on the current texel
    for (int y = 0; y < samplesY; y++) {
        for (int x = 0; x < samplesX; x++) {
            // Offset within the sample area
            vec2 offset = vec2(
                (float(x) + 0.5) / float(samplesX) - 0.5,
                (float(y) + 0.5) / float(samplesY) - 0.5
            ) * sampleArea;

            vec2 uv = fragTexCoord + offset;
#ifdef FASTTAB_KWIN
            uv = clamp(uv, lower, upper);
#endif
            color += texture(texture0, uv);
        }
    }

#ifdef FASTTAB_KWIN
    // KWin renders the intermediate window into premultiplied sRGB.
    vec4 result = encodingToNits(color / totalSamples, sourceNamedTransferFunction,
                                 sourceTransferFunctionParams.x, sourceTransferFunctionParams.y);
    result.rgb = (colorimetryTransform * vec4(result.rgb, 1.0)).rgb;
    result.rgb = doTonemapping(result.rgb);
    finalColor = nitsToDestinationEncoding(result);
#else
    finalColor = (color / totalSamples) * fragColor;
#endif
}
