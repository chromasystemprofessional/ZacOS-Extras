#include "xcmd.h"

#include <algorithm>
#include <cctype>

namespace zaccard {

namespace {

bool equalNoCase(const std::string &a, const std::string &b) {
	return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
		return std::tolower(uint8_t(x)) == std::tolower(uint8_t(y));
	});
}

} // namespace

std::vector<ExternalResource> externalResources(const Stack &stack) {
	std::vector<ExternalResource> out;
	for (const Resource &resource : stack.resources.all()) {
		if (resource.type != fourCC("XCMD") && resource.type != fourCC("XFCN")) continue;
		ExternalResource external;
		external.type = resource.type;
		external.id = resource.id;
		external.name = resource.name;
		external.codeSize = resource.data.size();
		out.push_back(std::move(external));
	}
	std::stable_sort(out.begin(), out.end(), [](const ExternalResource &a, const ExternalResource &b) {
		if (a.name.empty() != b.name.empty()) return !a.name.empty();
		if (!a.name.empty() && !equalNoCase(a.name, b.name)) {
			return std::lexicographical_compare(a.name.begin(), a.name.end(), b.name.begin(),
				b.name.end(), [](char x, char y) {
					return std::tolower(uint8_t(x)) < std::tolower(uint8_t(y));
				});
		}
		if (a.type != b.type) return a.type > b.type; /* XFCN before XCMD */
		return a.id < b.id;
	});
	return out;
}

const Resource *findExternal(const Stack &stack, const std::string &name, bool function) {
	if (name.empty()) return nullptr;
	return stack.resources.findNamed(fourCC(function ? "XFCN" : "XCMD"), name);
}

const Resource *findExternal(const Stack &stack, int16_t id, bool function) {
	return stack.resources.find(fourCC(function ? "XFCN" : "XCMD"), id);
}

std::string externalKind(const ExternalResource &external) {
	return fourCCString(external.type);
}

} // namespace zaccard
