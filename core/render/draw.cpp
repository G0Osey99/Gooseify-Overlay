#include "render/draw.h"

#include <windows.h>

#include <GL/gl.h>

#include <cstddef>

#include "imgui.h"

// ImGui's own OpenGL 2 backend asks the driver for a dozen settings before each draw, to put them back after.
// Every question makes a driver that works on its own thread stop and catch up with the game, and a driver that
// is made to wait often enough may give that thread up until the game closes. OpenGL's attribute stacks save the
// same settings without an answer having to come back.
namespace goose::render {

void DrawFrame(const ImDrawData* data) {
    const int width = (int)(data->DisplaySize.x * data->FramebufferScale.x);
    const int height = (int)(data->DisplaySize.y * data->FramebufferScale.y);
    if (width <= 0 || height <= 0 || !data->CmdListsCount) return;

    glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_CURRENT_BIT | GL_LIGHTING_BIT | GL_POLYGON_BIT | GL_SCISSOR_BIT | GL_TEXTURE_BIT |
                 GL_TRANSFORM_BIT | GL_VIEWPORT_BIT);
    glPushClientAttrib(GL_CLIENT_VERTEX_ARRAY_BIT);

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_LIGHTING);
    glDisable(GL_COLOR_MATERIAL);
    glEnable(GL_SCISSOR_TEST);
    glEnable(GL_TEXTURE_2D);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glShadeModel(GL_SMOOTH);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_NORMAL_ARRAY);

    glViewport(0, 0, width, height);
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    const ImVec2 at = data->DisplayPos, size = data->DisplaySize, scale = data->FramebufferScale;
    glOrtho(at.x, at.x + size.x, at.y + size.y, at.y, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    for (const ImDrawList* list : data->CmdLists) {
        const char* v = reinterpret_cast<const char*>(list->VtxBuffer.Data);
        glVertexPointer(2, GL_FLOAT, sizeof(ImDrawVert), v + offsetof(ImDrawVert, pos));
        glTexCoordPointer(2, GL_FLOAT, sizeof(ImDrawVert), v + offsetof(ImDrawVert, uv));
        glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(ImDrawVert), v + offsetof(ImDrawVert, col));
        for (const ImDrawCmd& cmd : list->CmdBuffer) {
            if (cmd.UserCallback) continue;  // Gooseify has none
            const float x0 = (cmd.ClipRect.x - at.x) * scale.x, y0 = (cmd.ClipRect.y - at.y) * scale.y;
            const float x1 = (cmd.ClipRect.z - at.x) * scale.x, y1 = (cmd.ClipRect.w - at.y) * scale.y;
            if (x1 <= x0 || y1 <= y0) continue;
            glScissor((int)x0, (int)((float)height - y1), (int)(x1 - x0), (int)(y1 - y0));
            glBindTexture(GL_TEXTURE_2D, (GLuint)(intptr_t)cmd.GetTexID());
            glDrawElements(GL_TRIANGLES, (GLsizei)cmd.ElemCount, sizeof(ImDrawIdx) == 2 ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT,
                           list->IdxBuffer.Data + cmd.IdxOffset);
        }
    }

    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glPopClientAttrib();
    glPopAttrib();
}

}  // namespace goose::render
