#pragma once

// Minecraft 1.8.9 names, per naming scheme (see docs/SPEC.md).
//   MCP: readable names. Lunar Client and deobfuscated dev setups.
//   SRG: Forge in production. Classes keep MCP names, members use func_/field_ ids.
//   Notch: vanilla and OptiFine. Obfuscated class and member names (ave = Minecraft).
// Descriptors are written with MCP class names; for Notch names they're translated through
// kNotchDescClasses. Notch names come from MCP's joined.srg for 1.8.9. Lunar's own C_ names
// are not in the table.
namespace goose::game::map {

#define GOOSE_CLASSES(X) \
    X(Minecraft, "Minecraft", "net.minecraft.client.Minecraft", "ave") \
    X(GuiIngame, "GuiIngame", "net.minecraft.client.gui.GuiIngame", "avo") \
    X(GuiNewChat, "GuiNewChat", "net.minecraft.client.gui.GuiNewChat", "avt") \
    X(ChatLine, "ChatLine", "net.minecraft.client.gui.ChatLine", "ava") \
    X(IChatComponent, "IChatComponent", "net.minecraft.util.IChatComponent", "eu") \
    X(ChatComponentText, "ChatComponentText", "net.minecraft.util.ChatComponentText", "fa") \
    X(GuiScreen, "GuiScreen", "net.minecraft.client.gui.GuiScreen", "axu") \
    X(Framebuffer, "Framebuffer", "net.minecraft.client.shader.Framebuffer", "bfw") \
    X(Session, "Session", "net.minecraft.util.Session", "avm") \
    X(NetHandlerPlayClient, "NetHandlerPlayClient", "net.minecraft.client.network.NetHandlerPlayClient", "bcy") \
    X(NetworkPlayerInfo, "NetworkPlayerInfo", "net.minecraft.client.network.NetworkPlayerInfo", "bdc") \
    X(ScorePlayerTeam, "ScorePlayerTeam", "net.minecraft.scoreboard.ScorePlayerTeam", "aul") \
    X(GameProfile, "GameProfile", "com.mojang.authlib.GameProfile", "com.mojang.authlib.GameProfile") /* authlib is never obfuscated */ \
    X(World, "World", "net.minecraft.world.World", "adm") \
    X(Scoreboard, "Scoreboard", "net.minecraft.scoreboard.Scoreboard", "auo") \
    X(ScoreObjective, "ScoreObjective", "net.minecraft.scoreboard.ScoreObjective", "auk") \
    X(Score, "Score", "net.minecraft.scoreboard.Score", "aum") \
    X(GuiPlayerTabOverlay, "GuiPlayerTabOverlay", "net.minecraft.client.gui.GuiPlayerTabOverlay", "awh") \
    X(GameSettings, "GameSettings", "net.minecraft.client.settings.GameSettings", "avh") \
    X(KeyBinding, "KeyBinding", "net.minecraft.client.settings.KeyBinding", "avb") \
    X(TextureManager, "TextureManager", "net.minecraft.client.renderer.texture.TextureManager", "bmj") \
    X(ITextureObject, "ITextureObject", "net.minecraft.client.renderer.texture.ITextureObject", "bmk") \
    X(FontRenderer, "FontRenderer", "net.minecraft.client.gui.FontRenderer", "avn") \
    X(UUID, "UUID", "java.util.UUID", "java.util.UUID") \
    X(Entity, "Entity", "net.minecraft.entity.Entity", "pk") \
    X(EntityArmorStand, "EntityArmorStand", "net.minecraft.entity.item.EntityArmorStand", "um") \
    X(EntityLivingBase, "EntityLivingBase", "net.minecraft.entity.EntityLivingBase", "pr") \
    X(PotionEffect, "PotionEffect", "net.minecraft.potion.PotionEffect", "pf") \
    X(EntityPlayerSP, "EntityPlayerSP", "net.minecraft.client.entity.EntityPlayerSP", "bew") \
    X(GuiChat, "GuiChat", "net.minecraft.client.gui.GuiChat", "awv") \
    X(GuiTextField, "GuiTextField", "net.minecraft.client.gui.GuiTextField", "avw") \
    X(EntityPlayer, "EntityPlayer", "net.minecraft.entity.player.EntityPlayer", "wn") \
    X(InventoryPlayer, "InventoryPlayer", "net.minecraft.entity.player.InventoryPlayer", "wm") \
    X(ItemStack, "ItemStack", "net.minecraft.item.ItemStack", "zx") \
    X(Item, "Item", "net.minecraft.item.Item", "zw") \
    X(ChatStyle, "ChatStyle", "net.minecraft.util.ChatStyle", "ez") \
    X(HoverEvent, "HoverEvent", "net.minecraft.event.HoverEvent", "ew") \
    X(HoverAction, "HoverEvent.Action", "net.minecraft.event.HoverEvent$Action", "ew$a")

enum Cls {
#define X(id, ...) id,
    GOOSE_CLASSES(X)
#undef X
    ClsCount
};

struct ClassName {
    const char* label;
    const char* mcp;    // dotted, for ClassLoader.loadClass
    const char* notch;  // vanilla's obfuscated name (unchanged for authlib and java classes)
};

struct MemberName {
    const char* label;
    Cls owner;
    const char* mcp;
    const char* srg;
    const char* notch;
    const char* desc;  // with MCP class names
    bool isStatic;
};

// Built from the same list as the enum, so a row can never land under the wrong name.
inline constexpr ClassName kClasses[ClsCount] = {
#define X(id, ...) {__VA_ARGS__},
    GOOSE_CLASSES(X)
#undef X
};

#define GOOSE_METHODS(X) \
    X(getMinecraft, "Minecraft.getMinecraft", Minecraft, "getMinecraft", "func_71410_x", "A", "()Lnet/minecraft/client/Minecraft;", true) \
    X(displayGuiScreen, "Minecraft.displayGuiScreen", Minecraft, "displayGuiScreen", "func_147108_a", "a", "(Lnet/minecraft/client/gui/GuiScreen;)V", false) \
    X(getFramebuffer, "Minecraft.getFramebuffer", Minecraft, "getFramebuffer", "func_147110_a", "b", "()Lnet/minecraft/client/shader/Framebuffer;", false) \
    X(getChatGUI, "GuiIngame.getChatGUI", GuiIngame, "getChatGUI", "func_146158_b", "d", "()Lnet/minecraft/client/gui/GuiNewChat;", false) \
    X(printChatMessage, "GuiNewChat.printChatMessage", GuiNewChat, "printChatMessage", "func_146227_a", "a", "(Lnet/minecraft/util/IChatComponent;)V", false) \
    X(getChatComponent, "ChatLine.getChatComponent", ChatLine, "getChatComponent", "func_151461_a", "a", "()Lnet/minecraft/util/IChatComponent;", false) \
    X(getUpdatedCounter, "ChatLine.getUpdatedCounter", ChatLine, "getUpdatedCounter", "func_74540_b", "b", "()I", false) \
    X(getUnformattedText, "IChatComponent.getUnformattedText", IChatComponent, "getUnformattedText", "func_150260_c", "c", "()Ljava/lang/String;", false) \
    X(newChatComponentText, "new ChatComponentText", ChatComponentText, "<init>", "<init>", "<init>", "(Ljava/lang/String;)V", false) \
    X(newGuiScreen, "new GuiScreen", GuiScreen, "<init>", "<init>", "<init>", "()V", false) \
    X(getSession, "Minecraft.getSession", Minecraft, "getSession", "func_110432_I", "L", "()Lnet/minecraft/util/Session;", false) \
    X(getUsername, "Session.getUsername", Session, "getUsername", "func_111285_a", "c", "()Ljava/lang/String;", false) \
    X(getNetHandler, "Minecraft.getNetHandler", Minecraft, "getNetHandler", "func_147114_u", "u", "()Lnet/minecraft/client/network/NetHandlerPlayClient;", false) \
    X(getPlayerInfoMap, "NetHandlerPlayClient.getPlayerInfoMap", NetHandlerPlayClient, "getPlayerInfoMap", "func_175106_d", "d", "()Ljava/util/Collection;", false) \
    X(getGameProfile, "NetworkPlayerInfo.getGameProfile", NetworkPlayerInfo, "getGameProfile", "func_178845_a", "a", "()Lcom/mojang/authlib/GameProfile;", false) \
    X(getPlayerTeam, "NetworkPlayerInfo.getPlayerTeam", NetworkPlayerInfo, "getPlayerTeam", "func_178850_i", "i", "()Lnet/minecraft/scoreboard/ScorePlayerTeam;", false) \
    X(getDisplayName, "NetworkPlayerInfo.getDisplayName", NetworkPlayerInfo, "getDisplayName", "func_178854_k", "k", "()Lnet/minecraft/util/IChatComponent;", false) \
    X(setDisplayName, "NetworkPlayerInfo.setDisplayName", NetworkPlayerInfo, "setDisplayName", "func_178859_a", "a", "(Lnet/minecraft/util/IChatComponent;)V", false) \
    X(formatPlayerName, "ScorePlayerTeam.formatPlayerName", ScorePlayerTeam, "formatPlayerName", "func_96667_a", "a", "(Lnet/minecraft/scoreboard/Team;Ljava/lang/String;)Ljava/lang/String;", true) \
    X(profileName, "GameProfile.getName", GameProfile, "getName", "getName", "getName", "()Ljava/lang/String;", false) \
    X(refreshChat, "GuiNewChat.refreshChat", GuiNewChat, "refreshChat", "func_146245_b", "b", "()V", false) \
    X(appendSibling, "IChatComponent.appendSibling", IChatComponent, "appendSibling", "func_150257_a", "a", "(Lnet/minecraft/util/IChatComponent;)Lnet/minecraft/util/IChatComponent;", false) \
    X(getScoreboard, "World.getScoreboard", World, "getScoreboard", "func_96441_U", "Z", "()Lnet/minecraft/scoreboard/Scoreboard;", false) \
    X(getObjectiveInDisplaySlot, "Scoreboard.getObjectiveInDisplaySlot", Scoreboard, "getObjectiveInDisplaySlot", "func_96539_a", "a", "(I)Lnet/minecraft/scoreboard/ScoreObjective;", false) \
    X(getSortedScores, "Scoreboard.getSortedScores", Scoreboard, "getSortedScores", "func_96534_i", "i", "(Lnet/minecraft/scoreboard/ScoreObjective;)Ljava/util/Collection;", false) \
    X(getPlayersTeam, "Scoreboard.getPlayersTeam", Scoreboard, "getPlayersTeam", "func_96509_i", "h", "(Ljava/lang/String;)Lnet/minecraft/scoreboard/ScorePlayerTeam;", false) \
    X(scorePlayerName, "Score.getPlayerName", Score, "getPlayerName", "func_96653_e", "e", "()Ljava/lang/String;", false) \
    X(getFormattedText, "IChatComponent.getFormattedText", IChatComponent, "getFormattedText", "func_150254_d", "d", "()Ljava/lang/String;", false) \
    X(getResponseTime, "NetworkPlayerInfo.getResponseTime", NetworkPlayerInfo, "getResponseTime", "func_178853_c", "c", "()I", false) \
    X(getLocationSkin, "NetworkPlayerInfo.getLocationSkin", NetworkPlayerInfo, "getLocationSkin", "func_178837_g", "g", "()Lnet/minecraft/util/ResourceLocation;", false) \
    X(getTextureManager, "Minecraft.getTextureManager", Minecraft, "getTextureManager", "func_110434_K", "P", "()Lnet/minecraft/client/renderer/texture/TextureManager;", false) \
    X(getTexture, "TextureManager.getTexture", TextureManager, "getTexture", "func_110581_b", "b", "(Lnet/minecraft/util/ResourceLocation;)Lnet/minecraft/client/renderer/texture/ITextureObject;", false) \
    X(getGlTextureId, "ITextureObject.getGlTextureId", ITextureObject, "getGlTextureId", "func_110552_b", "b", "()I", false) \
    X(getValueFromObjective, "Scoreboard.getValueFromObjective", Scoreboard, "getValueFromObjective", "func_96529_a", "c", "(Ljava/lang/String;Lnet/minecraft/scoreboard/ScoreObjective;)Lnet/minecraft/scoreboard/Score;", false) \
    X(getScorePoints, "Score.getScorePoints", Score, "getScorePoints", "func_96652_c", "c", "()I", false) \
    X(getRegisteredName, "ScorePlayerTeam.getRegisteredName", ScorePlayerTeam, "getRegisteredName", "func_96661_b", "b", "()Ljava/lang/String;", false) \
    X(getKeyCode, "KeyBinding.getKeyCode", KeyBinding, "getKeyCode", "func_151463_i", "i", "()I", false) \
    X(setKeyCode, "KeyBinding.setKeyCode", KeyBinding, "setKeyCode", "func_151462_b", "b", "(I)V", false) \
    X(resetKeyBindings, "KeyBinding.resetKeyBindingArrayAndHash", KeyBinding, "resetKeyBindingArrayAndHash", "func_74508_b", "b", "()V", true) \
    X(saveOptions, "GameSettings.saveOptions", GameSettings, "saveOptions", "func_74303_b", "b", "()V", false) \
    X(getTabList, "GuiIngame.getTabList", GuiIngame, "getTabList", "func_175181_h", "h", "()Lnet/minecraft/client/gui/GuiPlayerTabOverlay;", false) \
    X(getStringWidth, "FontRenderer.getStringWidth", FontRenderer, "getStringWidth", "func_78256_a", "a", "(Ljava/lang/String;)I", false) \
    X(profileId, "GameProfile.getId", GameProfile, "getId", "getId", "getId", "()Ljava/util/UUID;", false) \
    X(uuidToString, "UUID.toString", UUID, "toString", "toString", "toString", "()Ljava/lang/String;", false) \
    X(objectiveTitle, "ScoreObjective.getDisplayName", ScoreObjective, "getDisplayName", "func_96678_d", "d", "()Ljava/lang/String;", false) \
    X(uuidVersion, "UUID.version", UUID, "version", "version", "version", "()I", false) \
    X(getCustomNameTag, "Entity.getCustomNameTag", Entity, "getCustomNameTag", "func_95999_t", "aM", "()Ljava/lang/String;", false) \
    X(getActivePotionEffects, "EntityLivingBase.getActivePotionEffects", EntityLivingBase, "getActivePotionEffects", "func_70651_bq", "bl", "()Ljava/util/Collection;", false) \
    X(getPotionID, "PotionEffect.getPotionID", PotionEffect, "getPotionID", "func_76456_a", "a", "()I", false) \
    X(getDuration, "PotionEffect.getDuration", PotionEffect, "getDuration", "func_76459_b", "b", "()I", false) \
    X(getAmplifier, "PotionEffect.getAmplifier", PotionEffect, "getAmplifier", "func_76458_c", "c", "()I", false) \
    X(sendChatMessage, "EntityPlayerSP.sendChatMessage", EntityPlayerSP, "sendChatMessage", "func_71165_d", "e", "(Ljava/lang/String;)V", false) \
    X(fieldText, "GuiTextField.getText", GuiTextField, "getText", "func_146179_b", "b", "()Ljava/lang/String;", false) \
    X(addToSentMessages, "GuiNewChat.addToSentMessages", GuiNewChat, "addToSentMessages", "func_146239_a", "a", "(Ljava/lang/String;)V", false) \
    X(isUsingItem, "EntityPlayer.isUsingItem", EntityPlayer, "isUsingItem", "func_71039_bw", "bS", "()Z", false) \
    X(getItem, "ItemStack.getItem", ItemStack, "getItem", "func_77973_b", "b", "()Lnet/minecraft/item/Item;", false) \
    X(getIdFromItem, "Item.getIdFromItem", Item, "getIdFromItem", "func_150891_b", "b", "(Lnet/minecraft/item/Item;)I", true) \
    X(getChatStyle, "IChatComponent.getChatStyle", IChatComponent, "getChatStyle", "func_150256_b", "b", "()Lnet/minecraft/util/ChatStyle;", false) \
    X(setChatHoverEvent, "ChatStyle.setChatHoverEvent", ChatStyle, "setChatHoverEvent", "func_150209_a", "a", "(Lnet/minecraft/event/HoverEvent;)Lnet/minecraft/util/ChatStyle;", false) \
    X(newHoverEvent, "new HoverEvent", HoverEvent, "<init>", "<init>", "<init>", "(Lnet/minecraft/event/HoverEvent$Action;Lnet/minecraft/util/IChatComponent;)V", false)

enum Meth {
#define X(id, ...) id,
    GOOSE_METHODS(X)
#undef X
    MethCount
};

// Built from the same list as the enum, so a row can never land under the wrong name.
inline constexpr MemberName kMethods[MethCount] = {
#define X(id, ...) {__VA_ARGS__},
    GOOSE_METHODS(X)
#undef X
};

#define GOOSE_FIELDS(X) \
    X(ingameGUI, "Minecraft.ingameGUI", Minecraft, "ingameGUI", "field_71456_v", "q", "Lnet/minecraft/client/gui/GuiIngame;", false) \
    X(currentScreen, "Minecraft.currentScreen", Minecraft, "currentScreen", "field_71462_r", "m", "Lnet/minecraft/client/gui/GuiScreen;", false) \
    X(chatLines, "GuiNewChat.chatLines", GuiNewChat, "chatLines", "field_146252_h", "h", "Ljava/util/List;", false) \
    X(framebufferObject, "Framebuffer.framebufferObject", Framebuffer, "framebufferObject", "field_147616_f", "f", "I", false) \
    X(lineString, "ChatLine.lineString", ChatLine, "lineString", "field_74541_b", "b", "Lnet/minecraft/util/IChatComponent;", false) \
    X(scrollPos, "GuiNewChat.scrollPos", GuiNewChat, "scrollPos", "field_146250_j", "j", "I", false) \
    X(theWorld, "Minecraft.theWorld", Minecraft, "theWorld", "field_71441_e", "f", "Lnet/minecraft/client/multiplayer/WorldClient;", false) \
    X(gameSettings, "Minecraft.gameSettings", Minecraft, "gameSettings", "field_71474_y", "t", "Lnet/minecraft/client/settings/GameSettings;", false) \
    X(keyBindPlayerList, "GameSettings.keyBindPlayerList", GameSettings, "keyBindPlayerList", "field_74321_H", "al", "Lnet/minecraft/client/settings/KeyBinding;", false) \
    X(keyPressed, "KeyBinding.pressed", KeyBinding, "pressed", "field_74513_e", "h", "Z", false) \
    X(tabHeader, "GuiPlayerTabOverlay.header", GuiPlayerTabOverlay, "header", "field_175256_i", "i", "Lnet/minecraft/util/IChatComponent;", false) \
    X(tabFooter, "GuiPlayerTabOverlay.footer", GuiPlayerTabOverlay, "footer", "field_175255_h", "h", "Lnet/minecraft/util/IChatComponent;", false) \
    X(fontRendererObj, "Minecraft.fontRendererObj", Minecraft, "fontRendererObj", "field_71466_p", "k", "Lnet/minecraft/client/gui/FontRenderer;", false) \
    X(guiScale, "GameSettings.guiScale", GameSettings, "guiScale", "field_74335_Z", "aL", "I", false) \
    X(displayWidth, "Minecraft.displayWidth", Minecraft, "displayWidth", "field_71443_c", "d", "I", false) \
    X(displayHeight, "Minecraft.displayHeight", Minecraft, "displayHeight", "field_71440_d", "e", "I", false) \
    X(mcRunning, "Minecraft.running", Minecraft, "running", "field_71425_J", "B", "Z", false) \
    X(thePlayer, "Minecraft.thePlayer", Minecraft, "thePlayer", "field_71439_g", "h", "Lnet/minecraft/client/entity/EntityPlayerSP;", false) \
    X(loadedEntityList, "World.loadedEntityList", World, "loadedEntityList", "field_72996_f", "f", "Ljava/util/List;", false) \
    X(posX, "Entity.posX", Entity, "posX", "field_70165_t", "s", "D", false) \
    X(posZ, "Entity.posZ", Entity, "posZ", "field_70161_v", "u", "D", false) \
    X(displayedTitle, "GuiIngame.displayedTitle", GuiIngame, "displayedTitle", "field_175201_x", "x", "Ljava/lang/String;", false) \
    X(displayedSubTitle, "GuiIngame.displayedSubTitle", GuiIngame, "displayedSubTitle", "field_175200_y", "y", "Ljava/lang/String;", false) \
    X(titlesTimer, "GuiIngame.titlesTimer", GuiIngame, "titlesTimer", "field_175195_w", "w", "I", false) \
    X(chatInput, "GuiChat.inputField", GuiChat, "inputField", "field_146415_a", "a", "Lnet/minecraft/client/gui/GuiTextField;", false) \
    X(playerInventory, "EntityPlayer.inventory", EntityPlayer, "inventory", "field_71071_by", "bi", "Lnet/minecraft/entity/player/InventoryPlayer;", false) \
    X(mainInventory, "InventoryPlayer.mainInventory", InventoryPlayer, "mainInventory", "field_70462_a", "a", "[Lnet/minecraft/item/ItemStack;", false) \
    X(stackSize, "ItemStack.stackSize", ItemStack, "stackSize", "field_77994_a", "b", "I", false) \
    X(showText, "HoverEvent.Action.SHOW_TEXT", HoverAction, "SHOW_TEXT", "SHOW_TEXT", "a", "Lnet/minecraft/event/HoverEvent$Action;", true)

enum Fld {
#define X(id, ...) id,
    GOOSE_FIELDS(X)
#undef X
    FldCount
};

// Built from the same list as the enum, so a row can never land under the wrong name.
inline constexpr MemberName kFields[FldCount] = {
#define X(id, ...) {__VA_ARGS__},
    GOOSE_FIELDS(X)
#undef X
};

// MCP class names that appear in the descriptors above, with their Notch names, so a descriptor can
// be rewritten for vanilla. A class missing here leaves its member unresolved (shown as MISS).
struct ClassRename {
    const char* mcp;  // internal form, with slashes
    const char* notch;
};
inline constexpr ClassRename kNotchDescClasses[] = {
    {"net/minecraft/client/Minecraft", "ave"},
    {"net/minecraft/client/gui/GuiScreen", "axu"},
    {"net/minecraft/client/shader/Framebuffer", "bfw"},
    {"net/minecraft/client/gui/GuiNewChat", "avt"},
    {"net/minecraft/client/gui/GuiTextField", "avw"},
    {"net/minecraft/util/IChatComponent", "eu"},
    {"net/minecraft/util/Session", "avm"},
    {"net/minecraft/client/network/NetHandlerPlayClient", "bcy"},
    {"net/minecraft/scoreboard/ScorePlayerTeam", "aul"},
    {"net/minecraft/scoreboard/Team", "auq"},
    {"net/minecraft/scoreboard/Scoreboard", "auo"},
    {"net/minecraft/scoreboard/ScoreObjective", "auk"},
    {"net/minecraft/util/ResourceLocation", "jy"},
    {"net/minecraft/client/renderer/texture/TextureManager", "bmj"},
    {"net/minecraft/client/renderer/texture/ITextureObject", "bmk"},
    {"net/minecraft/scoreboard/Score", "aum"},
    {"net/minecraft/client/gui/GuiPlayerTabOverlay", "awh"},
    {"net/minecraft/client/gui/GuiIngame", "avo"},
    {"net/minecraft/client/multiplayer/WorldClient", "bdb"},
    {"net/minecraft/client/settings/GameSettings", "avh"},
    {"net/minecraft/client/settings/KeyBinding", "avb"},
    {"net/minecraft/client/gui/FontRenderer", "avn"},
    {"net/minecraft/client/entity/EntityPlayerSP", "bew"},
    {"net/minecraft/entity/player/InventoryPlayer", "wm"},
    {"net/minecraft/item/ItemStack", "zx"},
    {"net/minecraft/item/Item", "zw"},
    {"net/minecraft/util/ChatStyle", "ez"},
    {"net/minecraft/event/HoverEvent", "ew"},
    {"net/minecraft/event/HoverEvent$Action", "ew$a"},
};

}  // namespace goose::game::map
