#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "FactoryPresets.h"
#include "ParameterDefinitions.h"
#include "PresetKeys.h"
#include <functional>
#include "../DSP/Modulation/ModMatrix.h"
#include <vector>

namespace ric::core {

/** Moves a file to the bin. On Linux, JUCE does so only if there is a bin, and an account that never threw anything away has none yet */
inline bool moveToBin(const juce::File& file)
{
   #if JUCE_LINUX
    if (! juce::File("~/.Trash").isDirectory())
        juce::File("~/.local/share/Trash/files").createDirectory();
   #endif
    return file.moveToTrash();
}

class PresetManager {
public:
    static constexpr const char* kPresetExtension = ".kicpreset";
    static constexpr const char* kPresetPattern = "*.kicpreset;*.ricpreset"; // older patches still load

    PresetManager(juce::AudioProcessorValueTreeState& apvts,
                  ric::mod::ModMatrix& modMatrix,
                  juce::UndoManager& undoManager)
        : apvts_(apvts), modMatrix_(modMatrix), undoManager_(undoManager) {
        if (!userPresetDir_.exists()) {
            userPresetDir_.createDirectory();
            // Bring along patches saved under the plugin's former name
            const auto legacyDir = userPresetDir_.getParentDirectory().getParentDirectory()
                                       .getChildFile("RingsIntoClouds").getChildFile("Presets");
            for (const auto& f : legacyDir.findChildFiles(juce::File::findFiles, false, "*.ricpreset"))
                f.copyFileTo(userPresetDir_.getChildFile(f.getFileName()));
        }
        rescanPresets();
    }

    // The groups of the library: everything, favourites, last used, your own, or a category.
    // The arrows and Random stay within the chosen one
    static constexpr const char* kEverything = "All";
    static constexpr const char* kFavourites = "Favourites";
    static constexpr const char* kLastUsed = "Last used";
    static constexpr const char* kOwn = "User";

    template <typename Patch> static juce::String keyOf(const Patch& p) { return p.category + "/" + p.name; }

    std::vector<int> listed(const juce::String& group) const { // in the order shown
        std::vector<int> out;
        if (group == kLastUsed) {
            for (const auto& key : recent_.get())
                for (size_t i = 0; i < presets_.size(); ++i)
                    if (keyOf(presets_[i]) == key) { out.push_back(static_cast<int>(i)); break; }
            return out;
        }
        for (size_t i = 0; i < presets_.size(); ++i) {
            const auto& p = presets_[i];
            if (group == kEverything || (group == kOwn && !p.isFactory) || (group == kFavourites && favourites_.contains(keyOf(p)))
                || p.category.equalsIgnoreCase(group))
                out.push_back(static_cast<int>(i));
        }
        return out;
    }
    const juce::String& getGroup() const noexcept { return group_; }
    void setGroup(const juce::String& g) { group_ = g; }

    bool isFavourite(int index) const { return favourites_.contains(keyOf(presets_[static_cast<size_t>(index)])); }
    void toggleFavourite(int index) { favourites_.toggle(keyOf(presets_[static_cast<size_t>(index)])); }

    void rescanPresets() {
        favourites_.read(); // another window may have changed them
        recent_.read();
        presets_ = ric::presets::getFactoryPresets();

        if (userPresetDir_.isDirectory()) {
            auto files = userPresetDir_.findChildFiles(juce::File::findFiles, false, kPresetPattern);
            files.sort();
            for (const auto& f : files) {
                if (auto xml = juce::XmlDocument::parse(f)) {
                    ric::presets::FactoryPreset up;
                    up.name = xml->getStringAttribute("name", f.getFileNameWithoutExtension());
                    up.category = xml->getStringAttribute("category", "User");
                    up.poemLine = xml->getStringAttribute("poem", "Custom user patch by mtyas.");
                    up.isFactory = false;
                    up.userFile = f;

                    if (auto* paramsXml = xml->getChildByName("Parameters")) {
                        for (auto* p : paramsXml->getChildWithTagNameIterator("Param")) {
                            up.values[p->getStringAttribute("id")] = static_cast<float>(p->getDoubleAttribute("val", 0.0));
                        }
                    }
                    presets_.push_back(std::move(up));
                }
            }
        }

        categories_.clear();
        categories_.add("All");
        for (const auto& p : presets_) {
            if (!categories_.contains(p.category))
                categories_.add(p.category);
        }
        if (!categories_.contains("User"))
            categories_.add("User");
    }

    int getNumPresets() const noexcept { return static_cast<int>(presets_.size()); }
    int getCurrentIndex() const noexcept { return currentIndex_; }

    // Restores which preset is "current" (e.g. from saved session state) without touching parameters
    void setCurrentIndexSilently(int index) noexcept {
        if (!presets_.empty())
            currentIndex_ = index == kInitIndex ? kInitIndex : std::clamp(index, 0, static_cast<int>(presets_.size()) - 1);
    }
    const std::vector<ric::presets::FactoryPreset>& getAllPresets() const noexcept { return presets_; }
    const juce::StringArray& getCategories() const noexcept { return categories_; }
    juce::File getUserPresetDirectory() const noexcept { return userPresetDir_; }

    const ric::presets::FactoryPreset* getCurrentPreset() const noexcept {
        if (currentIndex_ == kInitIndex) return &initPreset_;
        if (currentIndex_ >= 0 && currentIndex_ < static_cast<int>(presets_.size()))
            return &presets_[static_cast<size_t>(currentIndex_)];
        return nullptr;
    }

    // The parts of a patch kept outside the parameters. loadExtras gets nullptr for patches that have none
    std::function<void(juce::XmlElement&)> saveExtras;
    std::function<void(const juce::XmlElement*)> loadExtras;

    static constexpr int kInitIndex = -1;

    // The blank Init patch: plain settings, no tides
    void loadInit() {
        currentIndex_ = kInitIndex;
        applyValues(initPreset_);
        modMatrix_.clearAll();
        modMatrix_.addDefaultPlaying();
        if (loadExtras) loadExtras(nullptr);
    }

    bool isInit() const noexcept { return currentIndex_ == kInitIndex; }

    void loadPreset(int index) {
        if (presets_.empty()) return;
        currentIndex_ = std::clamp(index, 0, static_cast<int>(presets_.size()) - 1);
        const auto& preset = presets_[static_cast<size_t>(currentIndex_)];
        applyValues(preset);
        recent_.toFront(keyOf(preset));

        if (!preset.isFactory && preset.userFile.existsAsFile()) {
            if (auto xml = juce::XmlDocument::parse(preset.userFile)) {
                if (auto* modXml = xml->getChildByName("ModMatrix")) {
                    loadModMatrixFromXml(modXml);
                }
                if (loadExtras) loadExtras(xml.get());
            }
        } else {
            modMatrix_.initDefaultPoeticRouting();
            if (loadExtras) loadExtras(nullptr);
        }
    }

private:
    void applyValues(const ric::presets::FactoryPreset& preset) {
        undoManager_.beginNewTransaction("Load Preset: " + preset.name);

        for (const auto& [paramId, val] : preset.values) {
            if (auto* param = ric::params::ID::isSetup(paramId) ? nullptr : apvts_.getParameter(paramId)) {
                param->setValueNotifyingHost(param->convertTo0to1(val));
            }
        }

        // Anything a preset does not mention (e.g. parameters added after it was written)
        // falls back to its default, so presets always sound the same.
        for (auto* p : apvts_.processor.getParameters()) {
            if (auto* withId = dynamic_cast<juce::RangedAudioParameter*>(p)) {
                if (!ric::params::ID::isSetup(withId->paramID) && preset.values.find(withId->paramID) == preset.values.end())
                    withId->setValueNotifyingHost(withId->getDefaultValue());
            }
        }
    }

public:

    // The next or previous patch of the group. From Init, "next" is its first patch and "previous" its last
    void stepPreset(int delta) {
        const auto shown = shownOrAll();
        const auto order = recent_.get(); // stepping through the last used ones leaves their order alone
        const int current = currentIndex_ == kInitIndex && delta < 0 ? static_cast<int>(presets_.size()) : currentIndex_;
        if (const int i = PresetKeys::step(shown, current, delta); i >= 0) loadPreset(i);
        if (group_ == kLastUsed)
            for (int i = order.size(); --i >= 0;) recent_.toFront(order[i]);
    }

    void loadRandomPreset() {
        if (const int i = PresetKeys::random(shownOrAll(), currentIndex_); i >= 0) loadPreset(i);
    }

    bool saveUserPreset(const juce::String& name, const juce::String& category, const juce::String& poemLine) {
        if (name.trim().isEmpty()) return false;
        const juce::String safeName = juce::File::createLegalFileName(name.trim());
        const juce::File targetFile = userPresetDir_.getChildFile(safeName + kPresetExtension);
        if (!savePresetToFile(targetFile, name.trim(), category.trim().isEmpty() ? "User" : category.trim(), poemLine))
            return false;

        rescanPresets();
        for (size_t i = 0; i < presets_.size(); ++i) {
            if (presets_[i].userFile == targetFile) {
                currentIndex_ = static_cast<int>(i);
                recent_.toFront(keyOf(presets_[i]));
                break;
            }
        }
        return true;
    }

    bool savePresetToFile(const juce::File& file, const juce::String& name, const juce::String& category, const juce::String& poemLine) const {
        juce::XmlElement root("RingsIntoCloudsPreset");
        root.setAttribute("name", name);
        root.setAttribute("category", category);
        root.setAttribute("poem", poemLine.isEmpty() ? "Custom patch crafted in Kings into Clowns." : poemLine);

        auto* paramsXml = root.createNewChildElement("Parameters");
        auto state = apvts_.copyState();
        for (int i = 0; i < state.getNumChildren(); ++i) {
            auto child = state.getChild(i);
            if (child.hasType("PARAM")) {
                auto* pNode = paramsXml->createNewChildElement("Param");
                pNode->setAttribute("id", child.getProperty("id").toString());
                pNode->setAttribute("val", static_cast<double>(child.getProperty("value")));
            }
        }

        auto* modXml = root.createNewChildElement("ModMatrix");
        saveModMatrixToXml(modXml);
        if (saveExtras) saveExtras(root);

        return root.writeTo(file);
    }

    bool importPresetFromFile(const juce::File& file) {
        if (!file.existsAsFile()) return false;
        const juce::File dest = userPresetDir_.getChildFile(file.getFileName());
        if (file != dest) {
            file.copyFileTo(dest);
        }
        rescanPresets();
        for (size_t i = 0; i < presets_.size(); ++i) {
            if (presets_[i].userFile == dest) {
                loadPreset(static_cast<int>(i));
                return true;
            }
        }
        return false;
    }

    bool deleteCurrentUserPreset() {
        const auto* p = getCurrentPreset();
        if (!p || p->isFactory || !p->userFile.existsAsFile()) return false;
        const auto key = keyOf(*p);
        if (!moveToBin(p->userFile)) return false;
        recent_.rename(key, {});
        favourites_.rename(key, {});
        rescanPresets();
        loadPreset(std::max(0, currentIndex_ - 1));
        return true;
    }

    // A new name and category for one of your own patches. The star goes along
    bool renameCurrentUserPreset(const juce::String& newName, const juce::String& newCategory) {
        const auto* p = getCurrentPreset();
        if (!p || p->isFactory || newName.trim().isEmpty() || !p->userFile.existsAsFile()) return false;
        const auto target = userPresetDir_.getChildFile(juce::File::createLegalFileName(newName.trim()) + kPresetExtension);
        const auto old = p->userFile;
        if (target != old && target.existsAsFile()) return false; // that name is another patch's
        auto xml = juce::XmlDocument::parse(old);
        if (xml == nullptr) return false;
        xml->setAttribute("name", newName.trim());
        xml->setAttribute("category", newCategory.trim().isEmpty() ? juce::String(kOwn) : newCategory.trim());
        if (!xml->writeTo(target)) return false;
        const auto oldKey = keyOf(*p);
        if (target != old) old.deleteFile();
        rescanPresets();
        for (size_t i = 0; i < presets_.size(); ++i)
            if (presets_[i].userFile == target) {
                currentIndex_ = static_cast<int>(i);
                recent_.rename(oldKey, keyOf(presets_[i]));
                favourites_.rename(oldKey, keyOf(presets_[i]));
            }
        return true;
    }

    void saveModMatrixToXml(juce::XmlElement* modXml) const {
        if (!modXml) return;
        modXml->setAttribute("playing", true); // the controllers' routes are among them
        const auto slots = modMatrix_.getSlots();
        for (size_t i = 0; i < slots.size(); ++i) {
            if (!slots[i].enabled && std::abs(slots[i].amount) < 0.0001f) continue;
            auto* sNode = modXml->createNewChildElement("Slot");
            sNode->setAttribute("index", static_cast<int>(i));
            sNode->setAttribute("src", static_cast<int>(slots[i].source));
            sNode->setAttribute("dst", static_cast<int>(slots[i].dest));
            sNode->setAttribute("amt", static_cast<double>(slots[i].amount));
            sNode->setAttribute("en", slots[i].enabled);
        }
    }

    void loadModMatrixFromXml(const juce::XmlElement* modXml) {
        if (!modXml) return;
        modMatrix_.clearAll();
        for (auto* sNode : modXml->getChildWithTagNameIterator("Slot")) {
            const int idx = sNode->getIntAttribute("index", -1);
            if (idx >= 0 && idx < static_cast<int>(ric::mod::ModMatrix::kMaxSlots)) {
                const auto src = static_cast<ric::mod::Source>(std::clamp(sNode->getIntAttribute("src", 0), 0, static_cast<int>(ric::mod::Source::Count) - 1));
                const auto dst = static_cast<ric::mod::Dest>(std::clamp(sNode->getIntAttribute("dst", 0), 0, static_cast<int>(ric::mod::Dest::Count) - 1));
                const float amt = static_cast<float>(sNode->getDoubleAttribute("amt", 0.0));
                const bool en = sNode->getBoolAttribute("en", true);
                modMatrix_.setSlot(static_cast<size_t>(idx), src, dst, amt, en);
            }
        }
        // Before they could be changed, the wheel, slide and aftertouch always did these
        if (!modXml->getBoolAttribute("playing", false)) modMatrix_.addDefaultPlaying();
    }

private:
    std::vector<int> shownOrAll() const {
        auto shown = listed(group_);
        return shown.empty() ? listed(kEverything) : shown;
    }

    juce::AudioProcessorValueTreeState& apvts_;
    ric::mod::ModMatrix& modMatrix_;
    juce::UndoManager& undoManager_;
    juce::File userPresetDir_ = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
                                    .getChildFile("mtyas").getChildFile("KingsIntoClowns").getChildFile("Presets");
    PresetKeys favourites_{ userPresetDir_.getChildFile("favourites.txt") };
    PresetKeys recent_{ userPresetDir_.getChildFile("last used.txt") };
    juce::String group_ = kEverything;
    std::vector<ric::presets::FactoryPreset> presets_;
    juce::StringArray categories_;
    int currentIndex_ = 0;
    ric::presets::FactoryPreset initPreset_ = ric::presets::getInitPreset();
};

} // namespace ric::core
