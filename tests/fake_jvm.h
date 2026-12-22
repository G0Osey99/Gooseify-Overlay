#pragma once
// A stand-in for the game's Java side: objects that hold what each method and field of mappings.h should
// give back, behind a real JNIEnv. Only the calls sidebar.cpp and hud.cpp make are there; any other
// crashes the test. It also watches the rules a real JVM would enforce by crashing or leaking: no call
// while an exception is pending, and every local frame closed again.
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <map>
#include <string>
#include <vector>

#include "game/internal.h"

namespace fake {
using namespace goose::game::map;

struct Object {
    std::string text;            // a String's
    std::vector<Object*> items;  // a collection's or an array's
    int cls = -1;                // its Cls, for IsInstanceOf
    std::map<int, Object*> gives, fields;  // by Meth and Fld
    std::map<int, double> numbers, values;  // the same for int methods, and int and double fields
    std::map<int, bool> throws;             // methods that throw
    std::string prefix, suffix;             // a team's
    std::map<std::string, Object*> teams;   // a scoreboard's, by player
};

inline std::deque<Object> heap;  // a deque: objects never move
inline int frames = 0, broken = 0;
inline bool pending = false;

inline Object* New() { return &heap.emplace_back(); }
inline Object* String(const std::string& s) {
    Object* o = New();
    o->text = s;
    return o;
}
inline Object* List(std::vector<Object*> items) {
    Object* o = New();
    o->items = std::move(items);
    return o;
}

constexpr intptr_t kToArray = 100000;
inline Object* Of(jobject o) { return reinterpret_cast<Object*>(o); }
inline jobject Ref(Object* o) { return reinterpret_cast<jobject>(o); }
inline int Id(jmethodID m) { return (int)(reinterpret_cast<intptr_t>(m) - 1); }
inline int Id(jfieldID f) { return (int)(reinterpret_cast<intptr_t>(f) - 1); }

inline void Touch(const void* object, const char* what) {
    if (pending) ++broken, std::printf("  JNI: %s with an exception pending\n", what);
    if (!object) ++broken, std::printf("  JNI: %s on null\n", what);
}
template <class V>
V Look(const std::map<int, V>& from, int id) {
    const auto it = from.find(id);
    return it == from.end() ? V{} : it->second;
}

inline jobject JNICALL CallObject(JNIEnv*, jobject self, jmethodID m, va_list args) {
    Touch(self, "CallObjectMethod");
    Object* o = Of(self);
    if (reinterpret_cast<intptr_t>(m) == kToArray) return self;
    if (Look(o->throws, Id(m))) {
        pending = true;
        return nullptr;
    }
    if (Id(m) == getPlayersTeam) {
        const auto it = o->teams.find(Of(va_arg(args, jobject))->text);
        return it == o->teams.end() ? nullptr : Ref(it->second);
    }
    return Ref(Look(o->gives, Id(m)));
}
inline jobject JNICALL CallStatic(JNIEnv*, jclass, jmethodID m, va_list args) {
    Touch(m, "CallStaticObjectMethod");
    const Object* team = Of(va_arg(args, jobject));  // formatPlayerName(team, name): the only one used
    const Object* name = Of(va_arg(args, jobject));
    return Ref(team ? String(team->prefix + name->text + team->suffix) : String(name->text));
}
inline jint JNICALL CallInt(JNIEnv*, jobject self, jmethodID m, va_list) {
    Touch(self, "CallIntMethod");
    if (Look(Of(self)->throws, Id(m))) pending = true;
    return (jint)Look(Of(self)->numbers, Id(m));
}
inline jint JNICALL CallStaticInt(JNIEnv*, jclass, jmethodID m, va_list args) {  // getIdFromItem(item): the only one used
    Touch(m, "CallStaticIntMethod");
    return (jint)Look(Of(va_arg(args, jobject))->numbers, getIdFromItem);
}
inline jboolean JNICALL CallBool(JNIEnv*, jobject self, jmethodID m, va_list) {
    Touch(self, "CallBooleanMethod");
    return Look(Of(self)->numbers, Id(m)) != 0;
}
inline jobject JNICALL GetObject(JNIEnv*, jobject self, jfieldID f) {
    Touch(self, "GetObjectField");
    return Ref(Look(Of(self)->fields, Id(f)));
}
inline jint JNICALL GetInt(JNIEnv*, jobject self, jfieldID f) {
    Touch(self, "GetIntField");
    return (jint)Look(Of(self)->values, Id(f));
}
inline jdouble JNICALL GetDouble(JNIEnv*, jobject self, jfieldID f) {
    Touch(self, "GetDoubleField");
    return Look(Of(self)->values, Id(f));
}
inline const char* JNICALL GetChars(JNIEnv*, jstring s, jboolean*) {
    Touch(s, "GetStringUTFChars");
    return Of(s)->text.c_str();
}
inline void JNICALL ReleaseChars(JNIEnv*, jstring, const char*) {}
inline jsize JNICALL ArrayLength(JNIEnv*, jarray a) {
    Touch(a, "GetArrayLength");
    return (jsize)Of(a)->items.size();
}
inline jobject JNICALL ArrayItem(JNIEnv*, jobjectArray a, jsize i) {
    Touch(a, "GetObjectArrayElement");
    return Ref(Of(a)->items.at((size_t)i));
}
inline jboolean JNICALL IsInstance(JNIEnv*, jobject o, jclass c) {
    Touch(o, "IsInstanceOf");
    return Of(o)->cls == (int)(reinterpret_cast<intptr_t>(c) - 1);
}
inline jint JNICALL Push(JNIEnv*, jint) {
    ++frames;
    return JNI_OK;
}
inline jobject JNICALL Pop(JNIEnv*, jobject) {
    if (--frames < 0) ++broken, std::printf("  JNI: a frame closed twice\n");
    return nullptr;
}
inline jboolean JNICALL Check(JNIEnv*) { return pending; }
inline void JNICALL Clear(JNIEnv*) { pending = false; }
inline void JNICALL Delete(JNIEnv*, jobject) {}

inline JNIEnv* Env() {
    static JNINativeInterface_ table{};
    static JNIEnv env{};
    table.CallObjectMethodV = CallObject;
    table.CallStaticObjectMethodV = CallStatic;
    table.CallIntMethodV = CallInt;
    table.CallStaticIntMethodV = CallStaticInt;
    table.CallBooleanMethodV = CallBool;
    table.GetObjectField = GetObject;
    table.GetIntField = GetInt;
    table.GetDoubleField = GetDouble;
    table.GetStringUTFChars = GetChars;
    table.ReleaseStringUTFChars = ReleaseChars;
    table.GetArrayLength = ArrayLength;
    table.GetObjectArrayElement = ArrayItem;
    table.IsInstanceOf = IsInstance;
    table.PushLocalFrame = Push;
    table.PopLocalFrame = Pop;
    table.ExceptionCheck = Check;
    table.ExceptionClear = Clear;
    table.DeleteLocalRef = Delete;
    env.functions = &table;
    return &env;
}

}  // namespace fake
