#include "documentinfo.h"

#include <QObject>

#include "components/comfymetadata/comfyksamplerparser.h"

void DocumentInfo::loadGenerationInfo() {
    if (generationInfoLoaded)
        return;
    generationInfoLoaded = true;
    generationInfo.clear();

    // ComfyUI writes its generation graph into PNG tEXt/zTXt chunks; other
    // formats never carry this data, so skip the parse attempt entirely.
    if (mFormat != "png" && mFormat != "apng")
        return;

    auto result = ComfyKSamplerParser::parseFromPng(filePath());
    if (!result) {
        // Most PNGs are not ComfyUI images; logFailure keeps those silent and
        // warns only about metadata that is present but could not be read.
        ComfyKSamplerParser::logFailure(filePath(), result.error());
        return;
    }

    const KSamplerInfo &info = *result;

    // Fixed display order: Checkpoint, CLIP, VAE, Sampler, Scheduler, Seed,
    // CFG, Denoise, Steps, LoRA. QList<QPair<>> (unlike QMap) preserves this
    // insertion order all the way through to the UI.
    if (!info.modelName.isEmpty())
        generationInfo.append({ QObject::tr("Checkpoint"), info.modelName });
    if (!info.clipName.isEmpty())
        generationInfo.append({ QObject::tr("CLIP"), info.clipName });
    if (!info.vaeName.isEmpty())
        generationInfo.append({ QObject::tr("VAE"), info.vaeName });
    if (!info.samplerName.isEmpty())
        generationInfo.append({ QObject::tr("Sampler"), info.samplerName });
    if (!info.scheduler.isEmpty())
        generationInfo.append({ QObject::tr("Scheduler"), info.scheduler });
    generationInfo.append({ QObject::tr("Seed"), QString::number(info.seed) });
    generationInfo.append({ QObject::tr("CFG"), QString::number(info.cfg, 'g', 4) });
    generationInfo.append({ QObject::tr("Denoise"), QString::number(info.denoise, 'g', 4) });
    generationInfo.append({ QObject::tr("Steps"), QString::number(info.steps) });
    if (!info.loraNames.isEmpty())
        generationInfo.append({ QObject::tr("LoRA"), info.loraNames.join(QStringLiteral(", ")) });
    if (!info.positivePrompt.isEmpty())
        generationInfo.append({ QObject::tr("Prompt"), info.positivePrompt });
}

QList<QPair<QString, QString>> DocumentInfo::getGenerationInfo() {
    if (!generationInfoLoaded)
        loadGenerationInfo();
    return generationInfo;
}
