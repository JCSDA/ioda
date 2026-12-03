/*
 * (C) Copyright 2022 UCAR
 * 
 * This software is licensed under the terms of the Apache Licence Version 2.0
 * which can be obtained at http://www.apache.org/licenses/LICENSE-2.0. 
 */

#include "ioda/ioPool/ReaderPoolFactory.h"

#include <set>
#include <string>

#include "oops/util/AssociativeContainers.h"
#include "oops/util/Logger.h"

namespace ioda {
namespace IoPool {

//---------------------------------------------------------------------
// ReaderPoolFactory
//---------------------------------------------------------------------

//-----------------------------------------------------------------------------------------
ReaderPoolFactory::ReaderPoolFactory(const std::string & name) {
  if (getMakers().find(name) != getMakers().end()) {
    throw std::runtime_error(name + " already registered in the ReaderPoolBase factory.");
  }
  getMakers()[name] = this;
}

//-----------------------------------------------------------------------------------------
std::unique_ptr<ReaderPoolBase> ReaderPoolFactory::create(const IoPoolParameters & configParams,
                                             const ReaderPoolCreationParameters & createParams) {
  oops::Log::trace() << "ReaderPoolFactory::create starting" << std::endl;

  const std::string name = configParams.readerPoolName;
  std::unique_ptr<ReaderPoolBase> ptr = getMaker(name).make(configParams, createParams);
  oops::Log::trace() << "ReaderPoolFactory::create done" << std::endl;
  return ptr;
}

//-----------------------------------------------------------------------------------------
ReaderPoolFactory& ReaderPoolFactory::getMaker(const std::string & name) {
  typename std::map<std::string, ReaderPoolFactory*>::iterator jloc = getMakers().find(name);

  if (jloc == getMakers().end()) {
    // DEPRECATED(reader pools): remove with the DEPRECATED_READER_POOLS build option
    // Point users of the deprecated readers to the OSDF reader first, and to the build
    // option second.
    static const std::set<std::string> deprecatedPools{
        "SinglePool", "NonoverlappingPool", "PrepInputFiles"};
    if (deprecatedPools.count(name) > 0) {
      throw eckit::BadParameter("io pool 'reader name: " + name + "' is deprecated and is not "
          "built by default. Please move to the OSDF reader, which has similar capabilities: "
          "remove the 'reader name' setting. If you cannot move to OSDF yet, rebuild ioda with "
          "-DIODA_ENABLE_DEPRECATED_READER_POOLS=ON as a temporary fallback, and let the ioda "
          "team know you use it.", Here());
    }

    std::string makerNameList;
    for (const auto& makerDetails : getMakers()) makerNameList += "\n  " + makerDetails.first;
    throw eckit::BadParameter(name + " does not exist in ioda::ReaderPoolFactory. "
                                "Possible values:" + makerNameList, Here());
  }

  return *jloc->second;
}

//-----------------------------------------------------------------------------------------
std::vector<std::string> ReaderPoolFactory::getMakerNames() {
  return oops::keys(getMakers());
}

//-----------------------------------------------------------------------------------------
std::map <std::string, ReaderPoolFactory*> & ReaderPoolFactory::getMakers() {
  static std::map <std::string, ReaderPoolFactory*> makers_;
  return makers_;
}

}  // namespace IoPool
}  // namespace ioda
