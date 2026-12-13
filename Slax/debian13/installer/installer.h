#pragma once

#include "translations.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct Partition
{
   std::string path,label,volumeLabel,filesystem,uuid,mount,type;
   uint64_t start=0,bytes=0,free=0;
   uint32_t number=0;
   bool readonly=false;
};

struct Device:Partition
{
   std::string id,name,detail,blocked,eraseBlocked,disk,diskId,layout;
   uint64_t diskBytes=0,sequence=0;
   uint32_t sector=512;
   bool usb=false,removable=false,system=false,virtualDisk=false;
#ifdef _WIN32
   uint32_t devInst=0;
#endif
   std::vector<Partition> partitions;
};

struct ImageEntry
{
   std::string path;
   uint64_t offset=0,bytes=0;
   bool directory=false;
   uint32_t mode=0644;
   std::string source={};
};

struct Image
{
   std::string path,name,error;
   uint64_t bytes=0, payload=0;
   std::vector<ImageEntry> entries;
   std::vector<std::string> filesystems={"vfat","fat","fat16","fat32","ntfs","ext2","ext3","ext4","xfs"};
};

enum Action { None, Browse, BrowseDirectory, Back, Next, Erase, Select, CheckSource, Confirm, Eject, Close };
enum WizardPage { WelcomePage, SourcePage, TargetPage, InstallationPage, FinishPage, PageCount };
// Use the same translated step names and welcome text on both platforms.
inline std::array<const char *,PageCount> wizardSteps()
{
   return {tr("Welcome"),tr("Slax source"),tr("Target drive"),tr("Installation"),tr("Finish")};
}

// Share the approved welcome copy between both native frontends.
inline std::array<const char *,3> welcomeText()
{
   return {
      tr("Slax Installer copies Slax to your chosen drive and makes it bootable, so you can start your computer directly into Slax."),
      tr("You will choose a source ISO image or a folder containing Slax files, then select the drive you want to install to."),
      tr("You can keep your existing files or erase the entire disk. Before installation begins, you will review and confirm a plan showing what will change.")
   };
}
struct InstallPlan;

std::vector<Device> scanDevices(const std::string &source);
std::string sourceImage();
FILE *openImage(const std::string &path);
std::string chooseImage(bool directory=false);
bool confirmInstall(const std::string &target,bool erase);
void showInstallError(const std::string &message);
void invalidate();
void windowAction(Action action);
int runWindow();

Image inspectImage(const std::string &path);
std::string filenameKey(const std::string &name);
std::string sizeText(uint64_t value,bool binary=false);
void printDevices(const std::vector<Device> &devices);
std::vector<Device> visibleTargets(std::vector<Device> devices);
bool efiPartition(const Partition &partition);
int deviceIcon(const Device &device);
std::string deviceLocation(const Device &device);

class Installer
{
public:
   Image iso;
   std::vector<Device> devices;
   std::string selected,target,ejectId,error;
   int page=WelcomePage,percent=0;
   Action pending=None;
   bool erase=false,confirming=false,choosing=false,ejected=false;
   std::atomic<bool> running{true};
   mutable std::mutex mutex;
   std::vector<Device> scanned;
   Image scannedIso;
   std::shared_ptr<const Image> inventory;
   std::string source;
   uint64_t revision=0,scannedRevision=0;
   std::chrono::steady_clock::time_point sourceCheckAfter;
   bool scanReady=false;
   std::thread scanner;
   std::thread writer;
   std::string status,writeError;
   int writtenPercent=0;
   bool writeDone=false;
   std::shared_ptr<InstallPlan> plan,scannedPlan;
   std::string requestId,scanError;
   bool requestErase=false;

   void startScan();
   void setImagePath(const std::string &path,bool immediate=false);
   void refresh(Action action,bool debounce=false);
   void tick();
   void activate(Action action,const std::string &id="");
   void stop();
   bool isSelected(const Device &device) const;
   bool indeterminate() const;
   bool busy() const;
   bool locked() const { return page==InstallationPage || pending==Eject; }
   bool canEject() const { return page==FinishPage && !ejectId.empty() && pending==None && !ejected; }
   const char *errorTitle() const;
   std::string heading() const;
   std::string stepText() const;
   std::string introduction() const;
   std::string progressText() const;
   std::string message() const;
   const char *nextLabel() const;
   bool canContinue() const;
};

extern Installer app;

// Read one original source file, retaining ISO offsets when the source is an image.
class SourceFile
{
   FILE *file=nullptr;
   bool owned=false;
public:
   SourceFile(FILE *image,const ImageEntry &entry);
   ~SourceFile();
   void read(void *data,size_t bytes);
};
