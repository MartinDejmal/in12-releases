#pragma once
#include "update_plan.h"

// The ESP8266 core re-reads staging flash through these interfaces inside
// Update.end(), BEFORE it writes eboot's copy command. A zero-length verifier
// consumes no trailer. This is a digest comparison, not a publisher signature.
namespace in12 {
class LocalWriter final : public ArduinoOtaSink, public BearSSL::HashSHA256, public UpdaterVerifyClass {
    UpdatePlan plan_;
    bool (*authorized_)()=nullptr;
    BearSSL::HashSHA256 incoming_;
    LocalImageValidator image_;
    bool running_=false, armed_=false, valid_=false, committed_=false;
    uint32_t written_=0, checked_=0;
    uint8_t header_[4]={};
    void release() {
        Update.installSignature(nullptr,nullptr);
        running_=armed_=false;
    }
    void begin() override {
        BearSSL::HashSHA256::begin();
        image_.begin();
        checked_=0;
        valid_=armed_;
    }
    void add(const void* bytes,uint32_t len) override {
        if (valid_) {
            BearSSL::HashSHA256::add(bytes,len);
            valid_=image_.add(static_cast<const uint8_t*>(bytes),len);
        }
        checked_+=len;
        if (!(checked_ & 4095)) yield();
    }
    uint32_t length() override { return 0; }
    bool verify(UpdaterHashClass* h,const void*,uint32_t len) override {
        if (!running_ || !armed_ || !valid_ || len || h!=this || checked_!=written_) return false;
        return plan_.matches(image_.finish(),checked_,h->hash()) && authorized_ && authorized_();
    }
public:
    bool running() const { return running_; }
    bool committed() const { return committed_; }
    bool arm(const UpdatePlan& plan,bool (*authorized)()) {
        if (running_ || committed_ || Update.isRunning()) return false;
        authorized_=authorized;
        plan_=plan;
        return true;
    }
    bool begin(uint32_t size,const char*) override {
        if (running_ || committed_ || !size || size!=plan_.size || Update.isRunning()) return false;
        written_=0;
        armed_=false;
        incoming_.begin();
        Update.installSignature(this,this);
        running_=Update.begin(size,U_FLASH);
        if (!running_) release();
        return running_;
    }
    bool write(uint8_t* data,size_t n) override {
        if (!running_ || !data || n>plan_.size-written_) return false;
        if (!n) return true;
        for (size_t i=0;i<n && written_+i<4;i++) header_[written_+i]=data[i];
        if (header_[0]!=0xe9 || (written_+n>=4 && (header_[2]!=2 || header_[3]!=0x40))) return false;
        incoming_.add(data,n);
        if (Update.write(data,n)!=n) return false;
        written_+=n;
        return true;
    }
    bool commit() override {
        if (!running_ || written_!=plan_.size || !Update.isFinished()) return false;
        incoming_.end();
        if (memcmp(incoming_.hash(),plan_.digest,32)) return false;
        armed_=true;
        committed_=Update.end(false);
        release();
        return committed_;
    }
    void abort() override {
        if (!running_) return;
        // The core has no abort(). Even with every byte present, end() must
        // reject an interrupted multipart request before scheduling eboot.
        armed_=false;
        if (Update.isRunning()) Update.end(false);
        release();
    }
};
}
