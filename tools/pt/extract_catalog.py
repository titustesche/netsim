#!/usr/bin/env python3
"""Learns Packet Tracer's device and module layouts from decoded Packet Tracer files.

Usage: python3 tools/pt/extract_catalog.py DECODED_XML_DIR > src/core/ptcatalog_generated.cpp

Packet Tracer keeps its device definitions in its binary, so saved files are the only source
of port layouts. Every *.xml in DECODED_XML_DIR (the output of `apppackettracer --pkt-decode`)
is read; the C++ data goes to stdout, a summary of what could not be learnt to stderr.

How names are learnt. A PORT element has no name: its name follows from its place in the
MODULE/SLOT tree. A slot's label is the path of SLOT indexes from the root ("0/1" is the
second slot of the module in the root's first slot). Which naming rule a model uses
(Serial0/1/0, FastEthernet0/1 counted from 1, FastEthernet0, Serial2) is chosen per model
as the one that explains the names its devices use: the `interface` lines of RUNNINGCONFIG
(IOS lists every physical interface) and the PORT names of cable ends. Version 9 files decide
the rule; older files whose names follow it add evidence. A name counts as known once some
file uses it; a module's names, with the slot label as %1, once some file uses them in any
slot. Unknown names are emitted empty. A module is verified in a model when that model's own
devices use all its port names; only verified modules are named in a model. A model is
namesComplete when its built-in names are known and its default modules are verified in it
(and every version 9 device of it uses only names the emitted layouts produce). A default
module is the one fitted in most devices of the model.
"""

import collections
import glob
import os
import re
import sys
import xml.etree.ElementTree as ET

# Slots whose module is part of the chassis: their ports are built-in ports.
NON_REMOVABLE = ('eNonRemovableModule', 'eNonRemovableInterfaceCard')
# Slots that never carry ports (audio jacks); left out of the slot list.
NO_PORTS = ('eTrs35',)
# Interface names that are not a PORT of the module tree: subinterfaces, virtual interfaces,
# console lines and the pins of IoT components. Same list as tests/tst_ptcatalog.cpp.
NOT_A_PORT = re.compile(
    r'\.|^(Vlan|Loopback|Tunnel|Port-channel|PRP-channel|Dialer|Virtual-Template|Virtual-Access|'
    r'VirtualPortGroup|Null|BVI|NVI|Async|Console|Auxiliary|wlan-ap|Wlan-GigabitEthernet)|^[AD]\d+$')
# The interface type a PORT/TYPE is named with.
PREFIX = {
    'eCopperFastEthernet': 'FastEthernet',
    'eFiberFastEthernet': 'FastEthernet',
    'eCopperGigabitEthernet': 'GigabitEthernet',
    'eFiberGigabitEthernet': 'GigabitEthernet',
    'eCopperEthernet': 'Ethernet',
    'eSerial': 'Serial',
    'eSmartSerial': 'Serial',
    'eCopperCoaxial': 'Coaxial',
    'eModem': 'Modem',
    'eHostWirelessA': 'Wireless',
    'eHostWirelessG': 'Wireless',
    'eHostWirelessN': 'Wireless',
    'eHostWirelessAC': 'Wireless',
    'eAccessPointWirelessA': 'Dot11Radio',
    'eAccessPointWirelessG': 'Dot11Radio',
    'eAccessPointWirelessN': 'Dot11Radio',
    'eAccessPointWirelessAC': 'Dot11Radio',
}
# Naming rules: (style, first number, count per interface type?). Earlier entries win ties.
#   path:  <type><slot label>/<n>   (Serial0/1/0, FastEthernet0/1)
#   label: <type><slot label>       (FastEthernet0 of a computer's card, Serial2 of a cloud)
#   index: <type><n>                (FastEthernet3 of an 819)
RULES = [(style, base, per_type) for style in ('path', 'label', 'index')
         for base in (0, 1) for per_type in (True, False)]

CONTROL = re.compile(r'[\x00-\x08\x0b\x0c\x0e-\x1f]')  # e.g. a raw \x03 from "banner motd ^C"


def text(element, tag):
    found = element.find(tag)
    return (found.text or '').strip() if found is not None else ''


class Group:
    """The ports of one module occurrence, with the label of the slot it sits in."""

    def __init__(self, label, types):
        self.label = label
        self.types = types


class Device:
    def __init__(self, path, major, engine):
        self.file = os.path.basename(path)
        self.major = major
        self.model = engine.find('TYPE').get('model') or ''
        self.pt_type = text(engine, 'TYPE')
        self.builtin_groups = []  # Group per non-removable module that has ports
        self.builtin = []         # (group index, position in group) per built-in port, document order
        self.slots = []           # (slot type, label, module id, module type, Group or None)
        self.used = set()         # names of PORTs this device's config and cables use
        root = engine.find('MODULE')
        if root is not None:
            self._walk(root, ())
        for line in engine.findall('RUNNINGCONFIG/LINE'):
            words = (line.text or '').split()
            if len(words) > 1 and words[0] == 'interface':
                self.used.add(words[1])
        # Templates are skeletons without PORTs: their portless modules say nothing.
        self.has_ports = bool(self.builtin) or any(s[4] is not None and s[4].types for s in self.slots)

    def _walk(self, module, path):
        group = None
        slot_index = 0
        for child in module:
            if child.tag == 'PORT':
                if group is None:
                    group = Group('/'.join(map(str, path)), [])
                    self.builtin_groups.append(group)
                self.builtin.append((len(self.builtin_groups) - 1, len(group.types)))
                group.types.append(text(child, 'TYPE'))
            elif child.tag == 'SLOT':
                label = '/'.join(map(str, path + (slot_index,)))
                slot_type = text(child, 'TYPE')
                inner = child.find('MODULE')
                slot_index += 1
                if slot_type in NON_REMOVABLE:
                    if inner is not None:
                        self._walk(inner, path + (slot_index - 1,))
                elif slot_type not in NO_PORTS:
                    if inner is None:
                        self.slots.append((slot_type, label, '', '', None))
                    else:
                        ports = [text(p, 'TYPE') for p in inner.findall('PORT')]
                        self.slots.append((slot_type, label, text(inner, 'MODEL'), text(inner, 'TYPE'),
                                           Group(label, ports)))

    def skeleton(self):
        return (tuple((g.label, len(g.types)) for g in self.builtin_groups),
                tuple((s[0], s[1]) for s in self.slots))

    def port_evidence(self):
        return {n for n in self.used if n and not NOT_A_PORT.search(n)}


def load(path):
    data = open(path, 'rb').read().decode('utf-8', errors='replace')
    root = ET.fromstring(CONTROL.sub(' ', data))
    try:
        major = int(text(root, 'VERSION').split('.')[0])
    except ValueError:
        major = 0
    devices = []
    by_ref = {}
    for index, element in enumerate(root.findall('NETWORK/DEVICES/DEVICE')):
        if element.find('ENGINE/TYPE') is None:
            print(f'{os.path.basename(path)}: device {index} without ENGINE/TYPE skipped', file=sys.stderr)
            continue
        device = Device(path, major, element.find('ENGINE'))
        devices.append(device)
        by_ref[str(index)] = device  # versions 5-7: positions in DEVICES
        ref = text(element, 'ENGINE/SAVE_REF_ID')
        if ref:
            by_ref[ref] = device
    for cable in root.findall('NETWORK/LINKS/LINK/CABLE'):
        end = None
        for child in cable:
            if child.tag in ('FROM', 'TO'):
                end = by_ref.get((child.text or '').strip())
            elif child.tag == 'PORT' and end is not None:
                end.used.add((child.text or '').strip())
                end = None
    return devices


def group_names(group, rule, label=None):
    """Names of a group's ports under a rule; None where the port type has no known prefix."""
    style, base, per_type = rule
    label = group.label if label is None else label
    counts = collections.Counter()
    names = []
    for i, port_type in enumerate(group.types):
        prefix = PREFIX.get(port_type)
        if prefix is None:
            names.append(None)
            continue
        n = (counts[prefix] if per_type else i) + base
        counts[prefix] += 1
        if style == 'label' and label:
            names.append(f'{prefix}{label}')
        elif style == 'path' and label:
            names.append(f'{prefix}{label}/{n}')
        else:
            names.append(f'{prefix}{n}')
    return names


def device_names(device, rule):
    names = []
    for group in device.builtin_groups:
        names += group_names(group, rule)
    for slot in device.slots:
        if slot[4] is not None:
            names += group_names(slot[4], rule)
    return [n for n in names if n is not None]


def most_common(counter):
    """Most frequent key; ties go to the smallest key so output is deterministic."""
    return min(counter.items(), key=lambda item: (-item[1], item[0]))[0]


class Model:
    def __init__(self, model_id, devices):
        self.id = model_id
        self.devices = devices
        newest = [d for d in devices if d.major >= 9 and d.builtin] or [d for d in devices if d.builtin] or devices
        skeletons9 = {d.skeleton() for d in devices if d.major >= 9 and d.has_ports}
        if len(skeletons9) > 1:
            print(f'{model_id}: {len(skeletons9)} different module trees in version 9 files', file=sys.stderr)
        self.skeleton = most_common(collections.Counter(d.skeleton() for d in newest))
        self.canonical = [d for d in devices if d.skeleton() == self.skeleton]
        reference = [d for d in self.canonical if d.major >= 9] or self.canonical
        self.pt_type = most_common(collections.Counter(d.pt_type for d in reference))
        self.builtin_types = []
        for position in range(len(reference[0].builtin)):
            types = collections.Counter()
            for d in reference:
                g, p = d.builtin[position]
                types[d.builtin_groups[g].types[p]] += 1
            self.builtin_types.append(most_common(types))
        self.slots = [(s[0], s[1]) for s in reference[0].slots]
        self.defaults = []
        for index in range(len(self.slots)):
            fitted = collections.Counter(d.slots[index][2] for d in self.canonical)
            choice = most_common(fitted)
            self.defaults.append(choice if fitted[choice] * 2 > len(self.canonical) else '')
        self.rule = self._choose_rule()
        # Devices whose every used name the rule explains; only they count as evidence.
        self.consistent = [d for d in self.canonical
                           if d.port_evidence() and d.port_evidence() <= set(device_names(d, self.rule))]
        self.builtin_names = []
        for position in range(len(self.builtin_types)):
            known = ''
            for d in self.consistent:
                g, p = d.builtin[position]
                name = group_names(d.builtin_groups[g], self.rule)[p]
                if name in d.used:
                    known = name
                    break
            self.builtin_names.append(known)
        self.evidence_version = max((d.major for d in self.consistent), default=0)
        self.verified = []  # set by learn() once module names are known
        self.names_complete = False

    def _choose_rule(self):
        def score(rule):
            result = []
            for newest in (True, False):
                explained_devices = explained_names = 0
                for d in self.canonical:
                    if newest and d.major < 9:
                        continue
                    names = device_names(d, rule)
                    if len(names) != len(set(names)):
                        return None
                    evidence = d.port_evidence()
                    explained_names += len(evidence & set(names))
                    explained_devices += bool(evidence) and evidence <= set(names)
                result += [explained_devices, explained_names]
            return result
        scored = [(score(rule), -i, rule) for i, rule in enumerate(RULES)]
        valid = [s for s in scored if s[0] is not None]
        return max(valid)[2] if valid else RULES[0]

    def module_observations(self):
        """(module id, port position, pattern, major) for every module port a consistent device
        names, and (module id, None, None, major) for every module fitted in one."""
        for d in self.consistent:
            for slot in d.slots:
                if slot[4] is None:
                    continue
                yield slot[2], None, None, d.major
                names = group_names(slot[4], self.rule)
                patterns = group_names(slot[4], self.rule, '%1')
                for position, name in enumerate(names):
                    if name is not None and name in d.used:
                        yield slot[2], position, patterns[position], d.major


class Module:
    def __init__(self, module_id, occurrences):
        self.id = module_id
        self.pt_type = most_common(collections.Counter(o[0] for o in occurrences))
        self.slot_types = sorted({o[1] for o in occurrences})
        with_ports = collections.Counter(tuple(o[2]) for o in occurrences if o[2])
        self.types = list(most_common(with_ports)) if with_ports else []
        self.names = [''] * len(self.types)
        self.ports_known = bool(with_ports) or any(not o[2] and o[3] >= 9 and o[4] for o in occurrences)


def learn(directory):
    devices = []
    for path in sorted(glob.glob(os.path.join(directory, '*.xml'))):
        try:
            devices += load(path)
        except ET.ParseError as error:
            print(f'{os.path.basename(path)}: skipped, {error}', file=sys.stderr)
    by_model = collections.defaultdict(list)
    for d in devices:
        if d.model:
            by_model[d.model].append(d)
    models = {model_id: Model(model_id, ds) for model_id, ds in sorted(by_model.items())}

    occurrences = collections.defaultdict(list)
    for d in devices:
        for slot in d.slots:
            if slot[2]:
                occurrences[slot[2]].append((slot[3], slot[0], slot[4].types, d.major, d.has_ports))
    modules = {module_id: Module(module_id, occ) for module_id, occ in sorted(occurrences.items())}

    # A module's pattern per port: the one version 9 files use most, else any version.
    observed = collections.defaultdict(collections.Counter)
    for model in models.values():
        for module_id, position, pattern, major in model.module_observations():
            if position is not None:
                observed[(module_id, position)][pattern] += 1000 if major >= 9 else 1
    for (module_id, position), patterns in sorted(observed.items()):
        module = modules[module_id]
        if position < len(module.names):
            module.names[position] = most_common(patterns)
            if len(patterns) > 1:
                print(f'{module_id} port {position}: patterns {dict(patterns)}', file=sys.stderr)

    for model in models.values():
        model.verified = verified_modules(model, modules)
        model.names_complete = complete(model, modules)
    return models, modules


def verified_modules(model, modules):
    """Modules fitted in this model's devices whose every port name those devices use."""
    fitted = set()
    named = set()
    for module_id, position, pattern, _ in model.module_observations():
        if position is None:
            fitted.add(module_id)
        else:
            named.add((module_id, position, pattern))
    result = []
    for module_id in sorted(fitted):
        module = modules[module_id]
        if module.ports_known and all(name and (module_id, position, name) in named
                                      for position, name in enumerate(module.names)):
            result.append(module_id)
    return result


def layout_names(device, model, modules):
    """The names a device's PORTs get from the emitted layouts (what Packet Tracer import does)."""
    names = list(model.builtin_names[:len(device.builtin)])
    for index, slot in enumerate(device.slots[:len(model.slots)]):
        module = modules.get(slot[2])
        if slot[2] in model.verified and module:
            names += [n.replace('%1', model.slots[index][1]) for n in module.names]
    return names


def complete(model, modules):
    if not model.consistent or '' in model.builtin_names:
        return False
    if any(default and default not in model.verified for default in model.defaults):
        return False
    for d in model.devices:  # every version 9 device must be explained by the emitted data
        if d.major >= 9 and not d.port_evidence() <= set(layout_names(d, model, modules)):
            return False
    return True


def quote(value):
    return '"' + value.replace('\\', '\\\\').replace('"', '\\"') + '"'


def ports_cpp(names, types):
    return '{' + ', '.join(f'{{{quote(n)}, {quote(t)}}}' for n, t in zip(names, types)) + '}'


def emit(models, modules, out):
    out.write('// Generated by tools/pt/extract_catalog.py from decoded Packet Tracer files; do not edit.\n'
              '// It holds layout facts only (model and module ids, port and slot types, slot labels,\n'
              '// port names); no Packet Tracer file or part of one is included.\n\n'
              '#include "core/ptcatalog.h"\n\nnamespace sim {\n\n'
              'const std::vector<PtModelLayout> &ptModelLayouts()\n{\n'
              '    static const std::vector<PtModelLayout> layouts = {\n')
    for model in models.values():
        slots = '{' + ', '.join(f'{{{quote(t)}, {quote(label)}}}' for t, label in model.slots) + '}'
        defaults = '{' + ', '.join(quote(d) for d in model.defaults) + '}'
        verified = '{' + ', '.join(quote(d) for d in model.verified) + '}'
        out.write(f'        {{{quote(model.id)}, {quote(model.pt_type)},\n'
                  f'         {ports_cpp(model.builtin_names, model.builtin_types)},\n'
                  f'         {slots},\n'
                  f'         {defaults},\n'
                  f'         {verified}, {"true" if model.names_complete else "false"}, {model.evidence_version}}},\n')
    out.write('    };\n    return layouts;\n}\n\n'
              'const std::vector<PtModuleLayout> &ptModuleLayouts()\n{\n'
              '    static const std::vector<PtModuleLayout> layouts = {\n')
    for module in modules.values():
        slot_types = '{' + ', '.join(quote(t) for t in module.slot_types) + '}'
        out.write(f'        {{{quote(module.id)}, {quote(module.pt_type)}, '
                  f'{ports_cpp(module.names, module.types)}, {slot_types}, '
                  f'{"true" if module.ports_known else "false"}}},\n')
    out.write('    };\n    return layouts;\n}\n\n'
              'const PtModelLayout *findPtModel(const QString &id)\n{\n'
              '    for (const PtModelLayout &layout : ptModelLayouts()) {\n'
              '        if (layout.id == id)\n            return &layout;\n    }\n    return nullptr;\n}\n\n'
              'const PtModuleLayout *findPtModule(const QString &id)\n{\n'
              '    for (const PtModuleLayout &layout : ptModuleLayouts()) {\n'
              '        if (layout.id == id)\n            return &layout;\n    }\n    return nullptr;\n}\n\n'
              '} // namespace sim\n')


def main():
    if len(sys.argv) != 2 or not os.path.isdir(sys.argv[1]):
        sys.exit(__doc__.split('\n\n')[1])
    models, modules = learn(sys.argv[1])
    emit(models, modules, sys.stdout)
    incomplete = [m.id for m in models.values() if not m.names_complete]
    print(f'{len(models)} models ({len(models) - len(incomplete)} with all names), {len(modules)} modules',
          file=sys.stderr)
    print('names incomplete: ' + ', '.join(incomplete), file=sys.stderr)


if __name__ == '__main__':
    main()
