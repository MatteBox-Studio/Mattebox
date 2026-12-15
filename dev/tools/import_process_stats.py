"""Extract audited native process counters; never imports the reference app runtime."""
import argparse
import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def section(source, start, end):
    begin = source.index(start)
    return source[begin:source.index(end, begin)].rstrip() + '\n'


def outputs(reference=None):
    source = reference or ROOT / 'dev/third_party/process_stats/process_stats_reference.cpp'
    raw = source.read_bytes().replace(b'\r\n',b'\n')
    expected = 'e7c257a8c82bd6dfc0880a27be87ce7221ce50ab5fd3478c84d6e946056de366'
    if hashlib.sha256(raw).hexdigest() != expected:
        raise ValueError('Audited process-counter input changed; review its provenance before importing')
    content = raw.decode('utf-8')
    content = content.replace('#include "../process_stats_backend.h"',
        '#include "../process_stats_backend.h"\n#include "../background_process.h"', 1)
    marker = 'double ProcessStatsBackend::currentProcessGpuPercent()'
    a = content.index(marker); b = content.index('ProcessStatsBackend::ProcessStatsBackend()', a)
    content = content[:a] + content[b:]
    content = content.replace('QVariantMap ProcessStatsBackend::sample(bool cpu,bool memory,bool gpu){',
        'QVariantMap ProcessStatsBackend::sample(bool cpu,bool memory,bool gpu){\n    if(!gpu)retireGpu();')
    marker = '    if(memory){'
    content = content.replace(marker,
        '    stats.insert("gpuStatus",m_gpuStatus);stats.insert("gpuNativeStatus",m_gpuError);\n'
        '    stats.insert("gpuQueryActive",m_gpuQuery!=0);stats.insert("gpuScratchBytes",m_gpuScratch.size());\n' + marker, 1)
    helper_sample = r'''QVariantMap productHelperMemorySample()
{
    QVariantMap sample;QVariantList details;double privateTotal=0.;int accepted=0;
    for(const auto &identity:BackgroundProcess::productHelperIdentities()){
        const auto pid=identity.pid;if(!BackgroundProcess::productHelperIdentityLive(identity))continue;
#ifdef Q_OS_WIN
        const auto process=OpenProcess(PROCESS_QUERY_INFORMATION|PROCESS_VM_READ,FALSE,DWORD(pid));if(!process)continue;
        const double value=workingSetPrivateMb(process,false);CloseHandle(process);
#elif defined(Q_OS_LINUX)
        const double value=linuxMemorySampleFromSmapsRollup(pid).value(QStringLiteral("uss"),-1.).toDouble();
#else
        const double value=-1.;
#endif
        if(value<0||!BackgroundProcess::productHelperIdentityLive(identity))continue;++accepted;privateTotal+=value;
        details.append(QVariantMap{{QStringLiteral("pid"),pid},{QStringLiteral("private"),value}});
    }
    sample.insert(QStringLiteral("private"),privateTotal);sample.insert(QStringLiteral("count"),accepted);sample.insert(QStringLiteral("details"),details);return sample;
}
'''
    content = content.replace('int totalPhysicalMemoryMb()\n{', helper_sample + 'int totalPhysicalMemoryMb()\n{', 1)
    content = content.replace(
        '        stats.insert("memory",own);stats.insert("memoryOwn",own);stats.insert("memoryProxy",0.);\n'
        '        stats.insert("memoryPercent",m_totalMemoryMb>0&&own>=0?own*100./m_totalMemoryMb:-1.);\n'
        '        stats.insert("memoryDetails",values);',
        '        const auto helpers=productHelperMemorySample();const double helper=helpers.value("private").toDouble();const double total=own<0?own:own+helper;\n'
        '        auto details=values;details.insert("helpers",helpers);\n'
        '        stats.insert("memory",total);stats.insert("memoryOwn",own);stats.insert("memoryProxy",helper);\n'
        '        stats.insert("memoryPercent",m_totalMemoryMb>0&&total>=0?total*100./m_totalMemoryMb:-1.);\n'
        '        stats.insert("memoryDetails",details);', 1)
    target = 'ui_runtime/cpp/runtime/imported/process_stats_backend.cpp'
    manifest = {'sources': {'dev/third_party/process_stats/process_stats_reference.cpp': expected},
        'provenance': 'Audited CPU/memory extraction preserved from CRF main cae87e79ef4729bb253b0ba4b69ef28217978c4d; historical SP source identities are retained in the snapshot provenance file',
        'outputs': {target: hashlib.sha256(content.encode('utf-8')).hexdigest()},
        'adaptations': ['Preserve audited CPU and memory implementation unchanged',
            'Delegate GPU capability, demand and retirement to process_stats_gpu.cpp',
            'Aggregate registered same-product helper private working sets, including supervised Linux workers validated before and after sampling, while retaining the main-process metric']}
    return {target: content, 'dev/config/process_stats_import.json': json.dumps(manifest, indent=2) + '\n'}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path)
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args()
    for relative, content in outputs(args.source).items():
        path = ROOT / relative
        if args.check:
            if not path.exists() or path.read_text(encoding='utf-8') != content:
                raise SystemExit('Native counter import drift: ' + relative)
        else:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(content, encoding='utf-8', newline='\n')


if __name__ == '__main__':
    main()
