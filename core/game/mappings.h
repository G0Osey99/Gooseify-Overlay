#pragma once

// Minecraft 1.8.9 names, per naming scheme (see docs/SPEC.md).
//   MCP: readable names. Lunar Client and deobfuscated dev setups.
//   SRG: Forge in production. Classes keep MCP names, members use func_/field_ ids.
// Descriptors are always written with MCP class names; both schemes use those for classes.
// Notch (vanilla/OptiFine) and Lunar's own C_ names are not in the table yet.
namespace goose::game::map {

enum Cls { Minecraft, GuiIngame, GuiNewChat, ChatLine, IChatComponent, ChatComponentText, GuiScreen, Framebuffer, ClsCount };

struct ClassName {
    const char* label;
    const char* mcp;  // dotted, for ClassLoader.loadClass
};

struct MemberName {
    const char* label;
    Cls owner;
    const char* mcp;
    const char* srg;
    const char* desc;
    bool isStatic;
};

inline constexpr ClassName kClasses[ClsCount] = {
    {"Minecraft", "net.minecraft.client.Minecraft"},
    {"GuiIngame", "net.minecraft.client.gui.GuiIngame"},
    {"GuiNewChat", "net.minecraft.client.gui.GuiNewChat"},
    {"ChatLine", "net.minecraft.client.gui.ChatLine"},
    {"IChatComponent", "net.minecraft.util.IChatComponent"},
    {"ChatComponentText", "net.minecraft.util.ChatComponentText"},
    {"GuiScreen", "net.minecraft.client.gui.GuiScreen"},
    {"Framebuffer", "net.minecraft.client.shader.Framebuffer"},
};

enum Meth { getMinecraft, displayGuiScreen, getFramebuffer, getChatGUI, printChatMessage, getChatComponent,
            getUpdatedCounter, getUnformattedText, newChatComponentText, newGuiScreen, MethCount };

inline constexpr MemberName kMethods[MethCount] = {
    {"Minecraft.getMinecraft", Minecraft, "getMinecraft", "func_71410_x", "()Lnet/minecraft/client/Minecraft;", true},
    {"Minecraft.displayGuiScreen", Minecraft, "displayGuiScreen", "func_147108_a", "(Lnet/minecraft/client/gui/GuiScreen;)V", false},
    {"Minecraft.getFramebuffer", Minecraft, "getFramebuffer", "func_147110_a", "()Lnet/minecraft/client/shader/Framebuffer;", false},
    {"GuiIngame.getChatGUI", GuiIngame, "getChatGUI", "func_146158_b", "()Lnet/minecraft/client/gui/GuiNewChat;", false},
    {"GuiNewChat.printChatMessage", GuiNewChat, "printChatMessage", "func_146227_a", "(Lnet/minecraft/util/IChatComponent;)V", false},
    {"ChatLine.getChatComponent", ChatLine, "getChatComponent", "func_151461_a", "()Lnet/minecraft/util/IChatComponent;", false},
    {"ChatLine.getUpdatedCounter", ChatLine, "getUpdatedCounter", "func_74540_b", "()I", false},
    {"IChatComponent.getUnformattedText", IChatComponent, "getUnformattedText", "func_150260_c", "()Ljava/lang/String;", false},
    {"new ChatComponentText", ChatComponentText, "<init>", "<init>", "(Ljava/lang/String;)V", false},
    {"new GuiScreen", GuiScreen, "<init>", "<init>", "()V", false},
};

enum Fld { ingameGUI, currentScreen, chatLines, framebufferObject, FldCount };

inline constexpr MemberName kFields[FldCount] = {
    {"Minecraft.ingameGUI", Minecraft, "ingameGUI", "field_71456_v", "Lnet/minecraft/client/gui/GuiIngame;", false},
    {"Minecraft.currentScreen", Minecraft, "currentScreen", "field_71462_r", "Lnet/minecraft/client/gui/GuiScreen;", false},
    {"GuiNewChat.chatLines", GuiNewChat, "chatLines", "field_146252_h", "Ljava/util/List;", false},
    {"Framebuffer.framebufferObject", Framebuffer, "framebufferObject", "field_147616_f", "I", false},
};

}  // namespace goose::game::map
