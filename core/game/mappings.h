#pragma once

// Minecraft 1.8.9 names, per naming scheme (see docs/SPEC.md).
//   MCP: readable names. Lunar Client and deobfuscated dev setups.
//   SRG: Forge in production. Classes keep MCP names, members use func_/field_ ids.
// Descriptors are always written with MCP class names; both schemes use those for classes.
// Notch (vanilla/OptiFine) and Lunar's own C_ names are not in the table yet.
namespace goose::game::map {

enum Cls { Minecraft, GuiIngame, GuiNewChat, ChatLine, IChatComponent, ChatComponentText, GuiScreen, Framebuffer,
           Session, NetHandlerPlayClient, NetworkPlayerInfo, ScorePlayerTeam, GameProfile,
           World, Scoreboard, ScoreObjective, Score, ClsCount };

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
    {"Session", "net.minecraft.util.Session"},
    {"NetHandlerPlayClient", "net.minecraft.client.network.NetHandlerPlayClient"},
    {"NetworkPlayerInfo", "net.minecraft.client.network.NetworkPlayerInfo"},
    {"ScorePlayerTeam", "net.minecraft.scoreboard.ScorePlayerTeam"},
    {"GameProfile", "com.mojang.authlib.GameProfile"},  // authlib is never obfuscated
    {"World", "net.minecraft.world.World"},
    {"Scoreboard", "net.minecraft.scoreboard.Scoreboard"},
    {"ScoreObjective", "net.minecraft.scoreboard.ScoreObjective"},
    {"Score", "net.minecraft.scoreboard.Score"},
};

enum Meth { getMinecraft, displayGuiScreen, getFramebuffer, getChatGUI, printChatMessage, getChatComponent,
            getUpdatedCounter, getUnformattedText, newChatComponentText, newGuiScreen,
            getSession, getUsername, getNetHandler, getPlayerInfoMap, getGameProfile, getPlayerTeam,
            getDisplayName, setDisplayName, formatPlayerName, profileName, refreshChat, appendSibling,
            getScoreboard, getObjectiveInDisplaySlot, getSortedScores, getPlayersTeam, scorePlayerName, MethCount };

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
    {"Minecraft.getSession", Minecraft, "getSession", "func_110432_I", "()Lnet/minecraft/util/Session;", false},
    {"Session.getUsername", Session, "getUsername", "func_111285_a", "()Ljava/lang/String;", false},
    {"Minecraft.getNetHandler", Minecraft, "getNetHandler", "func_147114_u", "()Lnet/minecraft/client/network/NetHandlerPlayClient;", false},
    {"NetHandlerPlayClient.getPlayerInfoMap", NetHandlerPlayClient, "getPlayerInfoMap", "func_175106_d", "()Ljava/util/Collection;", false},
    {"NetworkPlayerInfo.getGameProfile", NetworkPlayerInfo, "getGameProfile", "func_178845_a", "()Lcom/mojang/authlib/GameProfile;", false},
    {"NetworkPlayerInfo.getPlayerTeam", NetworkPlayerInfo, "getPlayerTeam", "func_178850_i", "()Lnet/minecraft/scoreboard/ScorePlayerTeam;", false},
    {"NetworkPlayerInfo.getDisplayName", NetworkPlayerInfo, "getDisplayName", "func_178854_k", "()Lnet/minecraft/util/IChatComponent;", false},
    {"NetworkPlayerInfo.setDisplayName", NetworkPlayerInfo, "setDisplayName", "func_178859_a", "(Lnet/minecraft/util/IChatComponent;)V", false},
    {"ScorePlayerTeam.formatPlayerName", ScorePlayerTeam, "formatPlayerName", "func_96667_a", "(Lnet/minecraft/scoreboard/Team;Ljava/lang/String;)Ljava/lang/String;", true},
    {"GameProfile.getName", GameProfile, "getName", "getName", "()Ljava/lang/String;", false},
    {"GuiNewChat.refreshChat", GuiNewChat, "refreshChat", "func_146245_b", "()V", false},
    {"IChatComponent.appendSibling", IChatComponent, "appendSibling", "func_150257_a", "(Lnet/minecraft/util/IChatComponent;)Lnet/minecraft/util/IChatComponent;", false},
    {"World.getScoreboard", World, "getScoreboard", "func_96441_U", "()Lnet/minecraft/scoreboard/Scoreboard;", false},
    {"Scoreboard.getObjectiveInDisplaySlot", Scoreboard, "getObjectiveInDisplaySlot", "func_96539_a", "(I)Lnet/minecraft/scoreboard/ScoreObjective;", false},
    {"Scoreboard.getSortedScores", Scoreboard, "getSortedScores", "func_96534_i", "(Lnet/minecraft/scoreboard/ScoreObjective;)Ljava/util/Collection;", false},
    {"Scoreboard.getPlayersTeam", Scoreboard, "getPlayersTeam", "func_96509_i", "(Ljava/lang/String;)Lnet/minecraft/scoreboard/ScorePlayerTeam;", false},
    {"Score.getPlayerName", Score, "getPlayerName", "func_96653_e", "()Ljava/lang/String;", false},
};

enum Fld { ingameGUI, currentScreen, chatLines, framebufferObject, lineString, scrollPos, theWorld, FldCount };

inline constexpr MemberName kFields[FldCount] = {
    {"Minecraft.ingameGUI", Minecraft, "ingameGUI", "field_71456_v", "Lnet/minecraft/client/gui/GuiIngame;", false},
    {"Minecraft.currentScreen", Minecraft, "currentScreen", "field_71462_r", "Lnet/minecraft/client/gui/GuiScreen;", false},
    {"GuiNewChat.chatLines", GuiNewChat, "chatLines", "field_146252_h", "Ljava/util/List;", false},
    {"Framebuffer.framebufferObject", Framebuffer, "framebufferObject", "field_147616_f", "I", false},
    {"ChatLine.lineString", ChatLine, "lineString", "field_74541_b", "Lnet/minecraft/util/IChatComponent;", false},
    {"GuiNewChat.scrollPos", GuiNewChat, "scrollPos", "field_146250_j", "I", false},
    {"Minecraft.theWorld", Minecraft, "theWorld", "field_71441_e", "Lnet/minecraft/client/multiplayer/WorldClient;", false},
};

}  // namespace goose::game::map
