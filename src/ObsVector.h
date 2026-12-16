/*
 * (C) Copyright 2017-2025 UCAR
 *
 * This software is licensed under the terms of the Apache Licence Version 2.0
 * which can be obtained at http://www.apache.org/licenses/LICENSE-2.0.
 */

#ifndef OBSVECTOR_H_
#define OBSVECTOR_H_

#include <ostream>
#include <string>
#include <vector>

#include "ioda/ObsSpaceAssociated.h"
#include "oops/base/ObsVariables.h"
#include "oops/util/ObjectCounter.h"
#include "oops/util/Printable.h"

namespace ioda {

template <typename DATATYPE> class ObsDataVector;
class ObsSpace;

//-----------------------------------------------------------------------------
/*! \brief ObsVector class to handle vectors in observation space for IODA
 *
 *  \details This class holds observation vector data. Examples of an obs vector
 *           are the y vector and the H(x) vector. The methods of this class
 *           that implement vector operations (e.g., bitwise add, bitwise subtract,
 *           dot product) are capable of handling missing values in the obs data.
 */

class ObsVector : public ObsSpaceAssociated,
                  public util::Printable,
                  private util::ObjectCounter<ObsVector> {
 public:
  static const std::string classname() {return "ioda::ObsVector";}

  explicit ObsVector(ObsSpace &, const std::string & name = "");
  ObsVector(const ObsVector &);
  ObsVector(ObsVector &&);
  ~ObsVector();

  ObsVector & operator = (const ObsVector &);
  ObsVector & operator = (ObsVector &&);
  ObsVector & operator*= (const double &);
  ObsVector & operator+= (const ObsVector &);
  ObsVector & operator-= (const ObsVector &);
  ObsVector & operator*= (const ObsVector &);
  ObsVector & operator/= (const ObsVector &);

  ObsVector & operator = (const ObsDataVector<float> &);

  void zero();

  /// Zero values appended form ObsSpace
  void zeroAppended();

  /// Set all elements to one (used in tests)
  void ones();

  /// Add \p beta * \p y to the current vector
  void axpy(const double & beta, const ObsVector & y);

  /// For each variable jvar in the current vector, add \p beta[jvar] * \p y[jloc * nvars_ + jvar]
  /// (i.e. \p beta[jvar] * \p y restricted to that variable). \p beta has to be of size nvars_.
  void axpy(const std::vector<double> & beta, const ObsVector & y);

  /// For each variable jvar and each location jloc in the current vector,
  /// add \p beta[jrec * nvars + jvar] * \p y[jloc * nvars + jvar], where jrec is the
  /// record number associated with jloc. \p beta has to be of size nrecs() * nvars_,
  void axpy_byrecord(const std::vector<double> & beta, const ObsVector & y);

  void invert();
  void random(const std::string& distType = "Normal", const double relvar = 1.0);

  /// Global (across all MPI tasks) dot product of this with \p other
  double dot_product_with(const ObsVector & other) const;

  /// Global (across all MPI tasks) dot product of this with \p other,
  /// variable by variable. Returns a vector of size nvars_.
  std::vector<double> multivar_dot_product_with(const ObsVector & other) const;

  /// Batched channel-wise dot products against multiple predictor ObsVectors:
  /// returns flat array of size (others.size() * nvars_), laid out as [jpred * nvars_ + jvar],
  /// using a SINGLE global MPI_Allreduce across all predictors and channels.
  std::vector<double> multivar_dot_products_with(const std::vector<ObsVector> & others) const;

  /// Dot product of this with \p other, for each variable-record combination.
  /// Returns a vector of size recs() * nvars_.
  std::vector<double> multivarrec_dot_product_with(const ObsVector & other) const;

  double rms() const;

  std::size_t size() const {return values_.size();}  // Size of vector in local memory
  const double & operator[](const std::size_t ii) const {return values_.at(ii);}
  double & operator[](const std::size_t ii) {return values_.at(ii);}

  /// Number of active observations (missing values not included) across all MPI tasks
  unsigned int nobs() const;

  /// Serialize observations local to this MPI task into a \p values vector
  /// (excluding vector elements that are missing values, or where mask is equal to
  /// missing values
  void serialize(std::vector<double> & values) const;
  void deserialize(const std::vector<double> & values, size_t & index);
  void maskAndSerialize(const ObsVector & mask, std::vector<double> & values) const;
  std::vector<size_t> maskAndSerialIndices(const ObsVector & mask) const;

  const double & toFortran() const;
  double & toFortran();

  ObsSpace & space() {return obsdb_;}
  const ObsSpace & space() const {return obsdb_;}
  std::vector<double> data() const {return values_;}
  const std::string & obstype() const;
  const oops::ObsVariables & varnames() const {return obsvars_;}
  std::size_t nvars() const {return nvars_;}
  std::size_t nlocs() const {return nlocs_;}
  size_t serialSize() const {return nlocs_*nvars_;}

  /// Set this ObsVector values to missing where \p mask has missing values
  void mask(const ObsVector & mask);

  /// Set this ObsVector values to missing where \p mask is > 0
  void mask(const ObsDataVector<int> & mask);

  bool has(const std::string & var) const {return obsvars_.has(var);}

  int64_t getSeed() const;

// I/O
  void save(const std::string &) const;
  void read(const std::string &);
  void readAppended(const std::string &);

  void reduce(const std::vector<bool> & keepLocs) override;
  void append() override;
  void syncAppend() override;

  std::string info(const std::string &) const;
  std::string info(const std::string &, const ObsDataVector<int> &) const;

 private:
  void print(std::ostream &) const override;
  void infoImpl(const std::string &,
                const std::vector<double> &, const std::vector<double> &,
                const std::vector<double> &, const std::vector<size_t> &,
                std::stringstream &) const;

  /*! \brief Associate ObsSpace object */
  ObsSpace & obsdb_;

  /*! \brief Variables */
  oops::ObsVariables obsvars_;

  /*! \brief Number of variables */
  std::size_t nvars_;

  /*! \brief Number of locations on this rank */
  std::size_t nlocs_;

  /*! \brief Index of the first observation that was last appended;
             equal to nlocs_ before the first append is called */
  std::size_t indexAppend_;

  /*! \brief Vector data */
  std::vector<double> values_;

  /*! \brief Missing data mark */
  const double missing_;

  /*! \brief private function to read values */
  void doRead(const std::string &, const std::size_t stloc = 0);
};
// -----------------------------------------------------------------------------

}  // namespace ioda

#endif  // OBSVECTOR_H_
