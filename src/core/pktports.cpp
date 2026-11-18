#include "core/pktports.h"

#include "core/catalog.h"
#include "core/ptcatalog.h"

#include <algorithm>
#include <functional>

namespace sim {

namespace {

bool isNonRemovable(const QString &type)
{
    return type == "eNonRemovableModule" || type == "eNonRemovableInterfaceCard";
}

template <typename Container>
bool contains(const Container &list, const QString &value)
{
    return std::find(list.begin(), list.end(), value) != list.end();
}

// What the walk finds, before naming.
struct Walked {
    struct Port {
        ptxml::Element *port;
        int slot; // -1 built-in
    };
    std::vector<Port> ports; // document order
    std::vector<QString> modules; // per removable slot
    std::vector<const ptxml::Element *> slotElements; // the removable SLOTs, same order
};

void walk(const ptxml::Element &module, Walked &out)
{
    for (const auto &child : module.children) {
        if (child->name == "PORT") {
            out.ports.push_back({child.get(), -1});
        } else if (child->name == "SLOT") {
            const QString type = child->textOf(u"TYPE");
            const ptxml::Element *inner = child->child(u"MODULE");
            if (isNonRemovable(type)) {
                if (inner)
                    walk(*inner, out);
            } else if (type != "eTrs35") {
                const int slot = int(out.modules.size());
                out.modules.push_back(inner ? inner->textOf(u"MODEL") : QString());
                out.slotElements.push_back(child.get());
                if (inner) {
                    for (const auto &port : inner->children) {
                        if (port->name == "PORT")
                            out.ports.push_back({port.get(), slot});
                    }
                }
            }
        }
    }
}

Walked walkEngine(const ptxml::Element &engine)
{
    Walked walked;
    if (const ptxml::Element *root = engine.child(u"MODULE"))
        walk(*root, walked);
    return walked;
}

} // namespace

std::vector<QString> ptFittedModules(const ptxml::Element &engine)
{
    return walkEngine(engine).modules;
}

std::vector<const ptxml::Element *> ptRemovableSlots(const ptxml::Element &engine)
{
    return walkEngine(engine).slotElements;
}

std::vector<PtPortRef> ptPortNames(ptxml::Element &engine)
{
    const Walked walked = walkEngine(engine);
    const ptxml::Element *type = engine.child(u"TYPE");
    const QString modelId = type ? type->attribute(u"model") : QString();

    // The names the model gives: built-in names, slot labels and a lookup for a card's ports.
    QStringList builtInNames;
    std::vector<PtSlotLayout> slotLayouts;
    std::function<const std::vector<PtPortLayout> *(const QString &)> cardPorts;
    std::vector<PtPortLayout> scratch;
    if (const DeviceModel *model = findModel(modelId)) {
        for (const PortSpec &port : model->ports)
            builtInNames << port.name;
        slotLayouts = model->moduleSlots;
        const PtModelLayout *layout = findPtModel(modelId);
        cardPorts = [model, layout, &scratch](const QString &id) -> const std::vector<PtPortLayout> * {
            const ModuleSpec *module = findModule(id);
            if (module && contains(model->offeredModules, id)) {
                scratch.clear();
                for (const PortSpec &port : module->ports)
                    scratch.push_back({port.name, port.ptType});
                return &scratch;
            }
            // A card NetSim does not offer (it cannot simulate it) can still sit in a file: the
            // generated layouts name it if its names are verified for this very model.
            const PtModuleLayout *known = findPtModule(id);
            if (known && layout && contains(layout->verifiedModules, id))
                return &known->ports;
            return nullptr;
        };
    } else if (const PtModelLayout *layout = findPtModel(modelId)) {
        for (const PtPortLayout &port : layout->builtIn)
            builtInNames << port.name;
        slotLayouts = layout->moduleSlots;
        cardPorts = [layout](const QString &id) -> const std::vector<PtPortLayout> * {
            const PtModuleLayout *module = findPtModule(id);
            if (!module || !contains(layout->verifiedModules, id))
                return nullptr;
            return &module->ports;
        };
    }

    std::vector<PtPortRef> result;
    size_t builtInIndex = 0;
    std::vector<size_t> inSlot(walked.modules.size(), 0);
    for (const Walked::Port &entry : walked.ports) {
        QString name;
        if (entry.slot < 0) {
            if (builtInIndex < size_t(builtInNames.size()))
                name = builtInNames[qsizetype(builtInIndex)];
            ++builtInIndex;
        } else {
            const size_t s = size_t(entry.slot);
            const size_t i = inSlot[s]++;
            const QString &module = walked.modules[s];
            const std::vector<PtPortLayout> *names =
                cardPorts && !module.isEmpty() && s < slotLayouts.size() ? cardPorts(module) : nullptr;
            if (names && i < names->size())
                name = QString((*names)[i].name).replace("%1", slotLayouts[s].label);
        }
        // The tree is the caller's to edit: hand back mutable PORTs.
        result.push_back({const_cast<ptxml::Element *>(entry.port), name, entry.port->textOf(u"TYPE"), entry.slot});
    }
    return result;
}

} // namespace sim
