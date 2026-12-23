#include "local_image.h"
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <vector>
#include <fstream>

using namespace in12;

namespace {
using Bytes = std::vector<uint8_t>;
const char marker[] = "IN12-HV1.0-LOCAL-I1-LAB-4M1M";

void put32(Bytes& data, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) data.push_back(static_cast<uint8_t>(value >> (8*i)));
}
void patch32(Bytes& data, size_t offset, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) data[offset+i] = static_cast<uint8_t>(value >> (8*i));
}
void header(Bytes& data, unsigned segments, uint32_t entry) {
    data.push_back(0xe9);
    data.push_back(static_cast<uint8_t>(segments));
    data.push_back(2);
    data.push_back(0x40);
    put32(data,entry);
}
void segment(Bytes& data, uint32_t address, const Bytes& payload, uint8_t& checksum) {
    put32(data,address);
    put32(data,static_cast<uint32_t>(payload.size()));
    for (uint8_t byte: payload) { data.push_back(byte); checksum ^= byte; }
}
void endImage(Bytes& data, uint8_t checksum) {
    while ((data.size() & 15) != 15) data.push_back(0);
    data.push_back(checksum);
}

// Independent bit-at-a-time implementation of Arduino elf2bin CRC.
uint32_t imageCrc(const Bytes& data) {
    uint32_t crc=0xffffffff;
    for (size_t i=0;i<data.size();++i) {
        const uint8_t byte = i>=0x1010 && i<0x1018 ? 0 : data[i];
        for (unsigned bit=0x80;bit;bit>>=1) {
            const bool feedback = bool(crc & 0x80000000u) != bool(byte & bit);
            crc <<= 1;
            if (feedback) crc ^= 0x04c11db7u;
        }
    }
    return crc;
}

Bytes makeImage(bool modern, bool withMarker, bool bootMarker=false, size_t legacyPayload=128) {
    Bytes data;
    uint8_t checksum=0xef;
    header(data,modern?2:1,0x4010f004);
    Bytes boot(64,0x23);
    if (bootMarker) memcpy(boot.data()+3,marker,sizeof marker);
    segment(data,0x4010f000,boot,checksum);
    if (modern) segment(data,0x3fff2000,Bytes(17,0x42),checksum);
    endImage(data,checksum);
    data.resize(0x1000,0xaa);

    header(data,modern?5:4,0x40100004);
    checksum=0xef;
    Bytes flash(modern?160:legacyPayload,0x65);
    if (modern) {
        for (unsigned i=0;i<8;++i) flash[i]=0;
        // Put marker across a 128-byte input-chunk boundary.
        if (withMarker) memcpy(flash.data()+108,marker,sizeof marker);
    }
    segment(data,0x40201010,flash,checksum);
    segment(data,0x40100000,Bytes(32,0xc0),checksum);
    if (modern) segment(data,0x40100020,Bytes(19,0x5d),checksum);
    segment(data,0x3ffe8000,Bytes(16,0x81),checksum);
    segment(data,0x3ffe8010,Bytes(21,0x71),checksum);
    endImage(data,checksum);
    if (modern) {
        patch32(data,0x1010,static_cast<uint32_t>(data.size()));
        patch32(data,0x1014,imageCrc(data));
    }
    return data;
}

LocalImageKind validate(const Bytes& data,size_t chunk,LocalImageError* error=nullptr) {
    LocalImageValidator parser;
    parser.begin();
    for (size_t i=0;i<data.size();i+=chunk) {
        const size_t count=data.size()-i < chunk ? data.size()-i : chunk;
        if (!parser.add(data.data()+i,count)) break;
    }
    const auto kind=parser.finish();
    if (error) *error=parser.error();
    if (kind!=LocalImageKind::unknown) assert(parser.size()==data.size());
    return kind;
}

void rejects(const Bytes& data,LocalImageError expected) {
    LocalImageError result;
    assert(validate(data,128,&result)==LocalImageKind::unknown);
    assert(result==expected);
}

LocalImageKind fileTest(const char* path) {
    std::ifstream input(path,std::ios::binary);
    if (!input) {
        fprintf(stderr,"Cannot open %s\n",path);
        abort();
    }
    LocalImageValidator parser;
    parser.begin();
    uint8_t chunk[128];
    while (input) {
        input.read(reinterpret_cast<char*>(chunk),sizeof chunk);
        if (!parser.add(chunk,static_cast<size_t>(input.gcount()))) break;
    }
    const auto kind=parser.finish();
    printf("%s: kind=%u error=%u bytes=%lu\n",path,unsigned(kind),unsigned(parser.error()),
           static_cast<unsigned long>(parser.size()));
    return kind;
}
}

int main(int argc,char** argv) {
    const auto good=makeImage(true,true);
    for (size_t chunk : {size_t(1),size_t(7),size_t(128),size_t(511)})
        assert(validate(good,chunk)==LocalImageKind::lab20);
    rejects(makeImage(true,false),LocalImageError::missingMarker);
    rejects(makeImage(true,false,true),LocalImageError::missingMarker);

    // Known legacy image requires the same exact length in addition to
    // structure and checksums. The caller must additionally compare hash.
    const size_t small=makeImage(false,false).size();
    const auto legacy=makeImage(false,false,false,128+legacySv12Size-small);
    assert(legacy.size()==legacySv12Size);
    assert(validate(legacy,128)==LocalImageKind::legacy12Candidate);
    rejects(makeImage(false,false),LocalImageError::badSize);

    Bytes broken=good;
    broken[0]=0x1f; broken[1]=0x8b;
    rejects(broken,LocalImageError::malformed);
    broken=good; broken[1]=4;
    rejects(broken,LocalImageError::malformed);
    broken=good; broken[2]=0;
    rejects(broken,LocalImageError::incompatibleTarget);
    broken=good; broken[3]=0x20;
    rejects(broken,LocalImageError::incompatibleTarget);
    broken=good; broken[0x1002]=3;
    rejects(broken,LocalImageError::incompatibleTarget);
    broken=good; broken[0x1003]=0x80;
    rejects(broken,LocalImageError::incompatibleTarget);
    broken=good; patch32(broken,8,0x3ffb0000);
    rejects(broken,LocalImageError::badSegment);
    broken=good; patch32(broken,12,0xffffffff);
    rejects(broken,LocalImageError::badSegment);
    broken=good; patch32(broken,4,0x4010f080);
    rejects(broken,LocalImageError::badSegment);
    broken=good; patch32(broken,0x1004,0x40107ffc);
    rejects(broken,LocalImageError::badSegment);
    broken=good; broken[0x0fff]=0;
    rejects(broken,LocalImageError::malformed);
    broken=good; broken[16]^=1;
    rejects(broken,LocalImageError::badChecksum);
    broken=good; broken[0x1018]^=1;
    rejects(broken,LocalImageError::badChecksum);
    broken=good; broken[0x1018]^=1; broken[0x1019]^=1;
    rejects(broken,LocalImageError::badCrc);
    broken=good; broken[0x1014]^=1;
    rejects(broken,LocalImageError::badCrc);
    broken=good; broken[0x1010]^=1;
    rejects(broken,LocalImageError::badSize);
    broken=good; broken.pop_back();
    rejects(broken,LocalImageError::truncated);
    broken=good; broken.push_back(0);
    rejects(broken,LocalImageError::badSize);

    LocalImageValidator parser;
    parser.begin();
    assert(!parser.add(good.data(),localImageMaxSize+1));
    assert(parser.finish()==LocalImageKind::unknown && parser.error()==LocalImageError::tooLarge);
    parser.begin();
    assert(parser.add(good.data(),good.size()));
    assert(parser.finish()==LocalImageKind::lab20);
    parser.begin();
    assert(parser.finish()==LocalImageKind::unknown && parser.error()==LocalImageError::truncated);

    // Optional real-bin checks, no fixture needed for the portable suite.
    for (int i=1;i<argc;i+=2) {
        assert(i+1<argc);
        assert(fileTest(argv[i+1]) == (!strcmp(argv[i],"--lab")?LocalImageKind::lab20 :
              !strcmp(argv[i],"--legacy")?LocalImageKind::legacy12Candidate : LocalImageKind::unknown));
    }
}
