#include "OpenGLRenderer.h"

#include <stdexcept>
#include <string>

namespace eld::render::opengl
{

    namespace
    {
        constexpr const char* PreviewVertexSource = R"GLSL(
layout(location = 0) in vec3 aPosition;
layout(location = 3) in vec2 aUv;
layout(location = 1) in vec4 aColor;
layout(location = 2) in vec3 aNormal;

uniform mat4 uMvp;
uniform mat4 uDiagnosticModel;
uniform int uDiagnostic;
uniform float uDepthBias;

out vec2 vUv;
out vec4 vColor;
out vec3 vDiagnosticNormal;

void main() {
    gl_Position = uMvp * vec4(posePosition(aPosition), 1.0);
    gl_Position.z += uDepthBias * gl_Position.w;

    vUv = aUv;
    vColor = aColor;
    if (uDiagnostic == 1) {
        vec3 normal = uPoseMode != 0 ? poseNormal(modelPose(), aNormal) : aNormal;
        vDiagnosticNormal = transpose(inverse(mat3(uDiagnosticModel))) * normal;
    }
}
)GLSL";

        constexpr const char* PreviewFragmentSource = R"GLSL(
#version 330 core

in vec2 vUv;
in vec4 vColor;
in vec3 vDiagnosticNormal;

uniform vec4 uBaseColor;
uniform sampler2D uTexture;
uniform int uHasTexture;
uniform int uAlphaMode;
uniform int uDiagnostic;
uniform uint uIdentifierBase;

out vec4 fragColor;

void main() {
    vec4 sampled = vec4(1.0);

    if (uHasTexture != 0) {
        sampled = texture(uTexture, vUv);
    }

    vec4 color = vColor * uBaseColor * sampled;

    if (uAlphaMode == 1) {
        if (color.a < 0.5) {
            discard;
        }
        color.a = 1.0;
    }
    else if (uAlphaMode == 0) {
        color.a = 1.0;
    }

    if (color.a <= 0.0) {
        discard;
    }

    if (uDiagnostic == 1) {
        fragColor = vec4(normalize(vDiagnosticNormal) * 0.5 + 0.5, 1.0);
    } else if (uDiagnostic == 2) {
        uint id = uIdentifierBase + uint(gl_PrimitiveID);
        fragColor = vec4(vec3(id & 255u, (id >> 8u) & 255u, (id >> 16u) & 255u) / 255.0, 1.0);
    } else {
        fragColor = color;
    }
}
)GLSL";

        GLuint compileShader(
            GLenum type,
            const char *source)
        {
            const GLuint shader =
                glCreateShader(type);

            glShaderSource(
                shader,
                1,
                &source,
                nullptr);

            glCompileShader(shader);

            GLint success = GL_FALSE;

            glGetShaderiv(
                shader,
                GL_COMPILE_STATUS,
                &success);

            if (success == GL_TRUE)
            {
                return shader;
            }

            GLint length = 0;

            glGetShaderiv(
                shader,
                GL_INFO_LOG_LENGTH,
                &length);

            std::string log(
                static_cast<std::size_t>(length),
                '\0');

            if (length > 0)
            {
                glGetShaderInfoLog(
                    shader,
                    length,
                    nullptr,
                    log.data());
            }

            glDeleteShader(shader);

            throw std::runtime_error(
                "Shader compilation failed:\n" +
                log);
        }

    }

    void OpenGLRenderer::initializeProgram()
    {
        const char *litVertexSource = R"(
        layout(location = 0) in vec3 aPosition;
        layout(location = 1) in vec4 aColor;
        layout(location = 2) in vec3 aNormal;
        layout(location = 3) in vec2 aUV;

        out vec4 vColor;
        out vec3 vNormal;
        out vec3 vDiagnosticNormal;
        uniform int uDiagnostic;
        out vec3 vWorldPosition;
        out vec4 vShadowPosition;
        uniform bool uEnhanced;
        uniform bool uShadowsEnabled;
        uniform mat4 uShadowMatrix;
        out vec2 vUV;

        uniform mat4 uModel;
        uniform mat4 uView;
        uniform mat4 uProjection;

        void main() {
            vec3 position = aPosition;
            vec3 normal = aNormal;
            if (uPoseMode != 0) {
                mat4 pose = modelPose();
                position = (pose * vec4(aPosition, 1.0)).xyz;
                normal = poseNormal(pose, aNormal);
            }
            vColor = aColor;
            vNormal =
                mat3(uModel) *
                normal;

            if (uDiagnostic == 1) {
                vDiagnosticNormal = transpose(inverse(mat3(uModel))) * normal;
            }
            vUV = aUV;
            if (uEnhanced) {
                vWorldPosition = (uModel * vec4(position, 1.0)).xyz;
                if (uShadowsEnabled) {
                    vShadowPosition = uShadowMatrix * vec4(vWorldPosition, 1.0);
                }
            }

            gl_Position =
                uProjection *
                uView *
                uModel *
                vec4(
                    position,
                    1.0
                );
        }
    )";

        const char *litFragmentSource = R"(
        #version 330 core

        in vec4 vColor;
        in vec3 vNormal;
        in vec3 vDiagnosticNormal;
        in vec3 vWorldPosition;
        in vec4 vShadowPosition;
        in vec2 vUV;

        out vec4 FragColor;

        uniform sampler2D uTexture;
        uniform bool uHasTexture;
        uniform vec4 uBaseColor;
        uniform bool uUnlit;
        uniform bool uEnhanced;
        uniform vec3 uSunDirection;
        uniform vec3 uAmbientLight;
        uniform vec3 uSunlightColor;
        uniform vec3 uCameraPosition;
        uniform vec3 uFogColor;
        uniform bool uWater;
        uniform float uWaterTime;
        uniform bool uShadowsEnabled;
        uniform sampler2DShadow uShadowMap;

        float sunlightVisibility(float diffuse) {
            vec3 shadow = vShadowPosition.xyz * 0.5 + 0.5;
            float edge = max(abs(vShadowPosition.x), abs(vShadowPosition.y));
            if (edge >= 1.0 || shadow.z <= 0.0 || shadow.z >= 1.0) {
                return 1.0;
            }
            float bias = mix(0.00135, 0.00035, diffuse);
            float lit = texture(uShadowMap, vec3(shadow.xy, shadow.z - bias));
            return mix(lit, 1.0, smoothstep(0.79, 1.0, edge));
        }
        uniform int uAlphaMode;
        uniform int uDiagnostic;
        uniform uint uIdentifierBase;

        void main() {
            float brightness =
                1.0;

            if (!uEnhanced && !uUnlit)
            {
                vec3 lightDirection =
                    normalize(
                        vec3(
                            0.5,
                            1.0,
                            0.4
                        )
                    );

                vec3 normal =
                    normalize(vNormal);

                float diffuse =
                    max(
                        dot(
                            normal,
                            lightDirection
                        ),
                        0.0
                    );

                brightness =
                    0.60 +
                    diffuse * 0.50f;
            }

            vec4 sampled =
                uHasTexture
                    ? texture(
                          uTexture,
                          vUV
                      )
                    : vec4(1.0);

            vec4 surfaceColor =
                vColor * uBaseColor * sampled;

            if (uAlphaMode == 1)
            {
                if (surfaceColor.a < 0.5)
                {
                    discard;
                }

                surfaceColor.a = 1.0;
            }
            else if (uAlphaMode == 0)
            {
                surfaceColor.a = 1.0;
            }

            if (surfaceColor.a <= 0.0)
            {
                discard;
            }

            if (uDiagnostic == 1) {
                FragColor = vec4(normalize(vDiagnosticNormal) * 0.5 + 0.5, 1.0);
                return;
            }
            if (uDiagnostic == 2) {
                uint id = uIdentifierBase + uint(gl_PrimitiveID);
                FragColor = vec4(vec3(id & 255u, (id >> 8u) & 255u, (id >> 16u) & 255u) / 255.0, 1.0);
                return;
            }
            if (uEnhanced) {
                float diffuse = max(dot(normalize(vNormal), uSunDirection), 0.0);
                vec3 sunlight = uSunlightColor * diffuse;
                vec3 lighting = uAmbientLight + sunlight;
                if (uUnlit) {
                    // Keep the existing terrain bake and gently tint its light.
                    lighting = mix(vec3(1.0), lighting, 0.25);
                }
                if (uShadowsEnabled && diffuse > 0.0) {
                    // Preserve some sky fill, even at full shadow coverage.
                    float shade = 1.0 - sunlightVisibility(diffuse);
                    lighting = max(lighting - shade * sunlight * (uUnlit ? 0.68 : 0.78), vec3(0.0));
                }
                float fog = 0.66 * smoothstep(21.0, 105.0, distance(vWorldPosition, uCameraPosition));
                vec3 color = surfaceColor.rgb * lighting;
                if (uWater) {
                    // World-space bands cross tile boundaries without sliding the old texels.
                    vec2 point = vWorldPosition.xz;
                    float ripple = sin(dot(point, vec2(2.9, 1.4)) + uWaterTime * 0.78539816) *
                                   cos(dot(point, vec2(-1.1, 3.5)) - uWaterTime * 1.57079633);
                    vec3 viewDirection = normalize(uCameraPosition - vWorldPosition);
                    float grazing = 1.0 - clamp(viewDirection.y, 0.0, 1.0);
                    color = mix(color * (1.035 + 0.095 * ripple),
                                vec3(0.43, 0.53, 0.60), 0.12 + 0.17 * grazing * grazing);
                }
                FragColor = vec4(mix(color, uFogColor, fog), surfaceColor.a);
            } else {
                FragColor = vec4(surfaceColor.rgb * brightness, surfaceColor.a);
            }
        }
    )";

        const bool preview = style_ == Style::UnlitPreview;
        const auto vertexSource = poseVertexSource(preview ? PreviewVertexSource : litVertexSource);
        program_ = createProgram(vertexSource.c_str(),
                                 preview ? PreviewFragmentSource : litFragmentSource);
        try {
            mainPose_ = poseUniforms(program_);
        } catch (...) {
            glDeleteProgram(program_);
            throw;
        }

        transformLocation_ = glGetUniformLocation(program_, preview ? "uMvp" : "uModel");
        textureLocation_ = glGetUniformLocation(program_, "uTexture");
        hasTextureLocation_ = glGetUniformLocation(program_, "uHasTexture");
        alphaModeLocation_ = glGetUniformLocation(program_, "uAlphaMode");

        diagnosticLocation_ = glGetUniformLocation(program_, "uDiagnostic");
        identifierBaseLocation_ = glGetUniformLocation(program_, "uIdentifierBase");

        baseColorLocation_ = glGetUniformLocation(program_, "uBaseColor");
        bool styleUniformsFound = false;
        if (preview)
        {
            depthBiasLocation_ = glGetUniformLocation(program_, "uDepthBias");
            diagnosticNormalMatrixLocation_ = glGetUniformLocation(program_, "uDiagnosticModel");
            styleUniformsFound = diagnosticNormalMatrixLocation_ >= 0 && baseColorLocation_ >= 0 && depthBiasLocation_ >= 0;
        }
        else
        {
            viewLocation_ = glGetUniformLocation(program_, "uView");
            projectionLocation_ = glGetUniformLocation(program_, "uProjection");
            unlitLocation_ = glGetUniformLocation(program_, "uUnlit");
            environmentEnabledLocation_ = glGetUniformLocation(program_, "uEnhanced");
            sunlightLocation_ = glGetUniformLocation(program_, "uSunDirection");
            ambientLightLocation_ = glGetUniformLocation(program_, "uAmbientLight");
            sunlightColorLocation_ = glGetUniformLocation(program_, "uSunlightColor");
            cameraPositionLocation_ = glGetUniformLocation(program_, "uCameraPosition");
            fogColorLocation_ = glGetUniformLocation(program_, "uFogColor");
            waterLocation_ = glGetUniformLocation(program_, "uWater");
            waterTimeLocation_ = glGetUniformLocation(program_, "uWaterTime");
            shadowsEnabledLocation_ = glGetUniformLocation(program_, "uShadowsEnabled");
            shadowMatrixLocation_ = glGetUniformLocation(program_, "uShadowMatrix");
            shadowSamplerLocation_ = glGetUniformLocation(program_, "uShadowMap");
            styleUniformsFound = viewLocation_ >= 0 && projectionLocation_ >= 0 &&
                unlitLocation_ >= 0 && environmentEnabledLocation_ >= 0 && sunlightLocation_ >= 0 &&
                ambientLightLocation_ >= 0 && sunlightColorLocation_ >= 0 &&
                cameraPositionLocation_ >= 0 && fogColorLocation_ >= 0 &&
                waterLocation_ >= 0 && waterTimeLocation_ >= 0 && shadowsEnabledLocation_ >= 0 &&
                shadowMatrixLocation_ >= 0 && shadowSamplerLocation_ >= 0;
        }

        if (!styleUniformsFound || baseColorLocation_ < 0 || transformLocation_ < 0 || textureLocation_ < 0 ||
            hasTextureLocation_ < 0 || alphaModeLocation_ < 0)
        {
            glDeleteProgram(program_);
            throw std::runtime_error("OpenGL renderer shader uniforms are incomplete");
        }
    }

    GLuint OpenGLRenderer::createProgram(const char* vertexSource, const char* fragmentSource)
    {
        const GLuint vertexShader = compileShader(GL_VERTEX_SHADER, vertexSource);
        GLuint fragmentShader = 0;

        try
        {
            fragmentShader =
                compileShader(
                    GL_FRAGMENT_SHADER,
                    fragmentSource);
        }
        catch (...)
        {
            glDeleteShader(
                vertexShader);

            throw;
        }

        const GLuint program = glCreateProgram();

        glAttachShader(
            program,
            vertexShader);

        glAttachShader(
            program,
            fragmentShader);

        glLinkProgram(
            program);

        glDeleteShader(
            vertexShader);

        glDeleteShader(
            fragmentShader);

        GLint success = GL_FALSE;

        glGetProgramiv(
            program,
            GL_LINK_STATUS,
            &success);

        if (success != GL_TRUE)
        {
            GLint length = 0;

            glGetProgramiv(
                program,
                GL_INFO_LOG_LENGTH,
                &length);

            std::string log(
                static_cast<std::size_t>(
                    length),
                '\0');

            if (length > 0)
            {
                glGetProgramInfoLog(
                    program,
                    length,
                    nullptr,
                    log.data());
            }

            glDeleteProgram(program);
            throw std::runtime_error(
                "Shader program linking failed:\n" +
                log);
        }

        return program;
    }
}
