#pragma once
// Stand-in for <jni.h> in the preview renderer: the UI only passes these types around.
struct JNIEnv_;
typedef JNIEnv_ JNIEnv;
typedef void* jclass;
