#version 410 core
layout (location = 0) in vec3 posAttr;
layout (location = 1) in vec4 colAttr;

out vec4 col;
uniform mat4 MVPMatrix;

void main(void)
{
    col = colAttr;
    gl_Position = MVPMatrix * vec4(posAttr, 1.0);

}
