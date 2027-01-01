#include "OptionsFile.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#if defined(__EMSCRIPTEN__)
#include <emscripten.h>

EM_JS(void, mcpe_options_save_js, (const char* text), {
	if (window.mcpeSettings && window.mcpeSettings.save) {
		window.mcpeSettings.save(UTF8ToString(text));
	}
});

EM_JS(char*, mcpe_options_load_js, (), {
	var s = (window.mcpeSettings && window.mcpeSettings.load) ? (window.mcpeSettings.load() || '') : '';
	if (!s) return 0;
	var len = lengthBytesUTF8(s) + 1;
	var ptr = _malloc(len);
	stringToUTF8(s, ptr, len);
	return ptr;
});
#endif

OptionsFile::OptionsFile() {
	// Only a fallback: Minecraft::reloadOptions redirects this to the writable
	// storage directory before anything reads or writes it.
#if defined(__APPLE__)	// iOS, in this codebase
	settingsPath = "./Documents/options.txt";
#else
	settingsPath = "options.txt";
#endif
}

void OptionsFile::setDirectory(const std::string& dir) {
	if (dir.empty()) return;
	settingsPath = dir + "/options.txt";
}

void OptionsFile::save(const StringVector& settings) {
#if defined(__EMSCRIPTEN__)
	{
		std::string joined;
		for (StringVector::const_iterator it = settings.begin(); it != settings.end(); ++it) {
			joined += *it;
			joined += "\n";
		}
		mcpe_options_save_js(joined.c_str());
	}
#endif
	FILE* pFile = fopen(settingsPath.c_str(), "w");
	if(pFile != NULL) {
		for(StringVector::const_iterator it = settings.begin(); it != settings.end(); ++it) {
			fprintf(pFile, "%s\n", it->c_str());
		}
		fclose(pFile);
	}
}

StringVector OptionsFile::getOptionStrings() {
	StringVector returnVector;
#if defined(__EMSCRIPTEN__)
	{
		char* jsText = mcpe_options_load_js();
		if (jsText != NULL) {
			char* cur = jsText;
			while (*cur) {
				char* nl = strchr(cur, '\n');
				if (nl) *nl = '\0';
				char* sep = strchr(cur, ':');
				if (sep != NULL) {
					*sep = '\0';
					char* value = sep + 1;
					size_t len = strlen(value);
					while (len > 0 && (value[len-1] == '\r' || value[len-1] == '\n'))
						value[--len] = '\0';
					returnVector.push_back(std::string(cur));
					returnVector.push_back(std::string(value));
				}
				if (!nl) break;
				cur = nl + 1;
			}
			free(jsText);
			if (!returnVector.empty())
				return returnVector;
		}
	}
#endif
	// This used to open with "w", which truncates the file and yields a stream
	// that cannot be read -- so loading options both returned nothing and
	// destroyed whatever had been saved. Nothing has ever persisted.
	FILE* pFile = fopen(settingsPath.c_str(), "r");
	if(pFile != NULL) {
		char lineBuff[256];
		while(fgets(lineBuff, sizeof lineBuff, pFile)) {
			// save() writes one "key:value" line per option, but Options::update
			// walks the vector two entries at a time expecting key then value.
			// Split here so the two halves agree.
			char* sep = strchr(lineBuff, ':');
			if (sep == NULL) continue;
			*sep = '\0';

			char* value = sep + 1;
			size_t len = strlen(value);
			while (len > 0 && (value[len-1] == '\n' || value[len-1] == '\r'))
				value[--len] = '\0';

			returnVector.push_back(std::string(lineBuff));
			returnVector.push_back(std::string(value));
		}
		fclose(pFile);
	}
	return returnVector;
}
