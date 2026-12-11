// Mod Loader's keyboard dialog (java/input.dex) in this plugin's own class loader: the class, and its native onResult,
// are this plugin's, whatever Mod Loader's menu does with its copy.
#include "keyboard.h"
#include "utils.h"
#include "xdl.h"
#include <jni.h>
#include <mutex>
#include <unordered_map>
#include <vector>

asm(".section .rodata\n.balign 8\n.global cleo_input_dex\ncleo_input_dex:\n.incbin \"" CLEO_INPUT_DEX "\"\n"
	".global cleo_input_dex_end\ncleo_input_dex_end:\n.previous");
extern "C" const char cleo_input_dex[], cleo_input_dex_end[];

namespace keyboard
{
	JNIEnv *(*GetJNIEnv)();
	jclass input;
	jmethodID input_show;
	std::mutex results_lock;
	std::vector<std::pair<int, std::string>> results;	// entered on the UI thread
	std::unordered_map<int, std::function<void(const std::string &)>> prompts;
	int next_prompt;

	void JNICALL on_result(JNIEnv *env, jclass, jint id, jstring text)
	{
		const char *c = env->GetStringUTFChars(text, nullptr);
		std::lock_guard<std::mutex> l(results_lock);
		results.emplace_back(id, c ? c : "");
		if (c) env->ReleaseStringUTFChars(text, c);
	}

	bool failed(JNIEnv *env, const char *what)
	{
		if (!env->ExceptionCheck()) return false;
		env->ExceptionDescribe();
		env->ExceptionClear();
		utils::log("keyboard: %s failed (a Java exception, see logcat)", what);
		return true;
	}

	JNIEnv *load()
	{
		JNIEnv *env = GetJNIEnv ? GetJNIEnv() : nullptr;
		if (!env || input) return input ? env : nullptr;
		jobject buf = env->NewDirectByteBuffer((void *)cleo_input_dex, cleo_input_dex_end - cleo_input_dex);
		jclass cl = env->FindClass("java/lang/ClassLoader");
		jobject parent = env->CallStaticObjectMethod(cl, env->GetStaticMethodID(cl, "getSystemClassLoader", "()Ljava/lang/ClassLoader;"));
		jclass mem = env->FindClass("dalvik/system/InMemoryDexClassLoader");
		jobject loader = failed(env, "dex") ? nullptr :
			env->NewObject(mem, env->GetMethodID(mem, "<init>", "(Ljava/nio/ByteBuffer;Ljava/lang/ClassLoader;)V"), buf, parent);
		jstring name = env->NewStringUTF("ml.Input");
		jobject c = loader && !failed(env, "dex loader") ?
			env->CallObjectMethod(loader, env->GetMethodID(cl, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;"), name) : nullptr;
		if (!c || failed(env, "ml.Input")) return nullptr;
		JNINativeMethod m{ (char *)"onResult", (char *)"(ILjava/lang/String;)V", (void *)&on_result };
		input_show = env->GetStaticMethodID((jclass)c, "show", "(Ljava/lang/String;Ljava/lang/String;II)V");
		if (!input_show || env->RegisterNatives((jclass)c, &m, 1) != 0 || failed(env, "ml.Input natives")) return nullptr;
		input = (jclass)env->NewGlobalRef(c);
		return env;
	}

	bool init(void *game)
	{
		GetJNIEnv = (JNIEnv *(*)())xdl_sym(game, "_Z24NVThreadGetCurrentJNIEnvv", NULL);
		return GetJNIEnv != NULL;
	}

	void prompt(const std::string &title, const std::string &value, int kind, std::function<void(const std::string &)> done)
	{
		JNIEnv *env = load();
		if (!env) return;
		int id = ++next_prompt;
		prompts[id] = std::move(done);
		jstring t = env->NewStringUTF(title.c_str()), v = env->NewStringUTF(value.c_str());
		env->CallStaticVoidMethod(input, input_show, t, v, id, kind);
		failed(env, "keyboard");
		env->DeleteLocalRef(t);
		env->DeleteLocalRef(v);
	}

	void run_results()
	{
		std::vector<std::pair<int, std::string>> done;
		{
			std::lock_guard<std::mutex> l(results_lock);
			done.swap(results);
		}
		for (auto &r : done)
			if (auto it = prompts.find(r.first); it != prompts.end()) { it->second(r.second); prompts.erase(it); }
	}
}
