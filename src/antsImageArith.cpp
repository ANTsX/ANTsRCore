#include <cmath>
#include <limits>
#include <algorithm>
#include <vector>
#include <string>
#include <RcppANTsR.h>

#include "itkBinaryFunctorImageFilter.h"
#include "itkCastImageFilter.h"
#include "itkDefaultConvertPixelTraits.h"
#include "itkImage.h"


/*
  Define S4 generics for group Arith: "+", "-", "*", "^", "%%", "%/%", "/"
*/

/*
  C++ modulus returns different results for negative inputs than R
    in C++: -5 %% 4 returns -2
    in R:   -5 %% 4 returns 3

    in R: x == (x %% y) + y * ( x %/% y )
*/

/*
  R's %% and %/% for doubles, ported from myfmod() and myfloor() in R's
  src/main/arithmetic.c. A plain floor(x / y) gives 3 %/% 0.1 == 30 (R: 29,
  since 0.1 is slightly more than 1/10) and x - y * floor(x / y) gives
  3 %% Inf == NaN (R: 3). R's "probable complete loss of accuracy in modulus"
  warning is omitted: these run in ITK worker threads, where calling R is not
  allowed.

  R does the correction x1 - floor(q) * x2 in long double. On Windows x86_64
  that is x87 80-bit, whose precision is a per-thread setting: the main thread
  has 64-bit mantissas but ITK's worker threads get the OS default of 53, so
  pixels in different regions of one image got different answers
  (3 %/% 0.1 gave 29 or 30). Here the residual is kept exactly, as an
  unevaluated sum hi + lo of two doubles, so the result is the same on every
  thread and platform. Rounding it to one double is not enough: for
  -2^-54 %% 1 the residual 1 - 2^-54 rounds to 1, and the second correction
  would then remove a whole period and give 0 instead of 1.
*/

/* x1 - f * x2 as hi + lo, exactly (barring overflow): an exact product
   (fma) and an exact sum (Knuth's TwoSum). */
inline void antsr_residual( double x1, double x2, double f, double & hi, double & lo )
{
  const double p = f * x2;
  const double pe = std::fma( f, x2, -p ); // f * x2 == p + pe
  hi = x1 - p;
  const double bv = hi - x1;
  const double se = ( x1 - ( hi - bv ) ) + ( -p - bv ); // x1 - p == hi + se
  lo = se - pe;
}

/* The residual of x1 - f * x2, as hi + lo, in units of s: when f * x2
   overflows although x1, x2 and f are finite, it is computed from x1 / 2 and
   x2 / 2 and s is 2. The product is then at most about |x1| + |x2|, so it
   fits after halving, and both operands are huge (|x1| near DBL_MAX, |x2|
   at least about 1/2), so halving them is exact. Without this,
   -1.7e308 %% 1e308 gave NaN (R: 3e307) and %/% gave Inf (R: -2). */
inline void antsr_residual_scaled( double & x1, double & x2, double f,
                                   double & hi, double & lo, double & s )
{
  s = 1;
  antsr_residual( x1, x2, f, hi, lo );
  if ( !std::isfinite( hi ) && std::isfinite( x1 ) && std::isfinite( x2 ) &&
       std::isfinite( f ) )
    {
    s = 2;
    x1 *= 0.5;
    x2 *= 0.5;
    antsr_residual( x1, x2, f, hi, lo );
    }
}

/* floor( ( hi + lo ) / x2 ) as k, and hi + lo - k * x2 as the returned
   remainder. k from hi alone can be off by one when lo flips the sign of the
   remainder or carries it to a full period, so it is corrected from the
   remainder. */
inline double antsr_mod_step( double hi, double lo, double x2, double & k )
{
  k = std::floor( hi / x2 );
  double r = std::fma( -k, x2, hi ) + lo;
  if ( x2 > 0 ? ( r < 0 ) : ( r > 0 ) )
    {
    k -= 1;
    }
  else if ( x2 > 0 ? ( r >= x2 ) : ( r <= x2 ) )
    {
    k += 1;
    }
  else
    {
    return r;
    }
  return std::fma( -k, x2, hi ) + lo;
}

inline double antsr_fmod( double x1, double x2 )
{
  if ( x2 == 0.0 )
    {
    return std::numeric_limits< double >::quiet_NaN();
    }
  if ( std::fabs( x2 ) * std::numeric_limits< double >::epsilon() > 1 &&
       std::isfinite( x1 ) && std::fabs( x1 ) <= std::fabs( x2 ) )
    {
    return ( std::fabs( x1 ) == std::fabs( x2 ) ) ? 0 :
      ( ( x1 < 0 && x2 > 0 ) || ( x2 < 0 && x1 > 0 ) ) ? x1 + x2 : x1;
    }
  const double q = x1 / x2;
  double hi, lo, k, s;
  antsr_residual_scaled( x1, x2, std::floor( q ), hi, lo, s );
  if ( !std::isfinite( hi ) )
    {
    return hi - std::floor( hi / x2 ) * x2;
    }
  return s * antsr_mod_step( hi, lo, x2, k );
}

inline double antsr_idiv( double x1, double x2 )
{
  const double q = x1 / x2;
  if ( x2 == 0.0 || std::fabs( q ) * std::numeric_limits< double >::epsilon() > 1 ||
       !std::isfinite( q ) )
    {
    return q;
    }
  if ( std::fabs( q ) < 1 )
    {
    return ( q < 0 ) ? -1 :
      ( ( x1 < 0 && x2 > 0 ) || ( x1 > 0 && x2 < 0 ) ) ? -1 : 0;
    }
  double hi, lo, k, s;
  antsr_residual_scaled( x1, x2, std::floor( q ), hi, lo, s );
  if ( !std::isfinite( hi ) )
    {
    return std::floor( q ) + std::floor( hi / x2 );
    }
  antsr_mod_step( hi, lo, x2, k );
  return std::floor( q ) + k;
}


namespace itk
   {

   /* Class to return the nth element for data types with more than one component
    * and the first value for one element data type
    */
   template< typename DataType >
   class ANTsR_GetDataValue
   {
   public:
     ANTsR_GetDataValue() {}
     ~ANTsR_GetDataValue() {}

     typedef itk::DefaultConvertPixelTraits<DataType> ConvertType;
     typedef itk::NumericTraits<DataType>             TraitsType;
     typedef typename TraitsType::ValueType           ValueType;

     bool operator!=(const ANTsR_GetDataValue &) const
     {
       return false;
     }

     bool operator==(const ANTsR_GetDataValue & other) const
     {
       return !( *this != other );
     }

     static inline ValueType NthValue (unsigned long i, const DataType & A ) {
       if ( TraitsType::GetLength(A)==1 ) {
         return ConvertType::GetNthComponent(0,A);
       }
       else {
         return ConvertType::GetNthComponent(i,A);
       }

     }
   };

   namespace Functor
   {
     template< typename DataType >
     class ANTsR_IDiv
     {
     public:
       ANTsR_IDiv() {}
       ~ANTsR_IDiv() {}

       typedef itk::DefaultConvertPixelTraits<DataType> ConvertType;
       typedef itk::NumericTraits<DataType>             TraitsType;
       typedef typename TraitsType::ValueType           ValueType;
       typedef ANTsR_GetDataValue<DataType>             GetValueType;

       bool operator!=(const ANTsR_IDiv &) const
       {
         return false;
       }

      bool operator==(const ANTsR_IDiv & other) const
       {
         return !( *this != other );
       }

      inline DataType operator()(const DataType & A, const DataType & B ) const
       {
         //return static_cast<TOutput>( std::floor( static_cast<double>(A) / B ) );

         DataType output;
         unsigned int nComponents = std::max( TraitsType::GetLength(A),TraitsType::GetLength(B));
         TraitsType::SetLength(output,nComponents);


         for ( unsigned int i=0; i<nComponents; i++) {
           ValueType aVal = GetValueType::NthValue(i,A);
           ValueType bVal = GetValueType::NthValue(i,B);

           ConvertType::SetNthComponent(i, output,
              static_cast<ValueType>( antsr_idiv( static_cast<double>(aVal),
                                                  static_cast<double>(bVal) ) ) );
         }
         return output;
       }
     };

     template< typename DataType >
     class ANTsR_Mod
     {
     public:
       ANTsR_Mod() {}
       ~ANTsR_Mod() {}

       typedef itk::DefaultConvertPixelTraits<DataType> ConvertType;
       typedef itk::NumericTraits<DataType>             TraitsType;
       typedef typename TraitsType::ValueType           ValueType;
       typedef ANTsR_GetDataValue<DataType>             GetValueType;

       bool operator!=(const ANTsR_Mod &) const
       {
         return false;
       }

      bool operator==(const ANTsR_Mod & other) const
       {
         return !( *this != other );
       }

       inline DataType operator()(const DataType & A, const DataType & B ) const
       {
         //return static_cast<TOutput>( std::floor( static_cast<double>(A) / B ) );

         DataType output;
         unsigned int nComponents = std::max( TraitsType::GetLength(A),TraitsType::GetLength(B));
         TraitsType::SetLength(output,nComponents);

         for ( unsigned int i=0; i<nComponents; i++) {

           ValueType aVal = GetValueType::NthValue(i,A);
           ValueType bVal = GetValueType::NthValue(i,B);

           ValueType val = static_cast<ValueType>( antsr_fmod( static_cast<double>(aVal),
                                                               static_cast<double>(bVal) ) );

           ConvertType::SetNthComponent(i, output, val);

         }
         return output;
       }
     };

    template< typename DataType >
    class ANTsR_Add
    {
    public:
      ANTsR_Add() {}
      ~ANTsR_Add() {}

      typedef itk::DefaultConvertPixelTraits<DataType> ConvertType;
      typedef itk::NumericTraits<DataType>             TraitsType;
      typedef typename TraitsType::ValueType           ValueType;
      typedef ANTsR_GetDataValue<DataType>             GetValueType;

      bool operator!=(const ANTsR_Add &) const
      {
        return false;
      }

      bool operator==(const ANTsR_Add & other) const
      {
        return !( *this != other );
      }

      inline DataType operator()(const DataType & A, const DataType & B ) const
      {
        unsigned int nComponents = std::max( TraitsType::GetLength(A),TraitsType::GetLength(B));
        DataType output;
        TraitsType::SetLength(output, nComponents);

        for (unsigned int i=0; i<nComponents; i++)
        {
          ValueType val = GetValueType::NthValue(i,A) + GetValueType::NthValue(i,B);
          ConvertType::SetNthComponent(i,output,val);
        }
        return output;
      }
    };

    template< typename DataType >
    class ANTsR_Subtract
    {
    public:
      ANTsR_Subtract() {}
      ~ANTsR_Subtract() {}

      typedef itk::DefaultConvertPixelTraits<DataType> ConvertType;
      typedef itk::NumericTraits<DataType>             TraitsType;
      typedef typename TraitsType::ValueType           ValueType;
      typedef ANTsR_GetDataValue<DataType>             GetValueType;

      bool operator!=(const ANTsR_Subtract &) const
      {
        return false;
      }

      bool operator==(const ANTsR_Subtract & other) const
      {
        return !( *this != other );
      }

      inline DataType operator()(const DataType & A, const DataType & B ) const
      {
        unsigned int nComponents = std::max( TraitsType::GetLength(A),TraitsType::GetLength(B));
        DataType output;
        TraitsType::SetLength(output, nComponents);

        for (unsigned int i=0; i<nComponents; i++)
        {
          ValueType val = GetValueType::NthValue(i,A) - GetValueType::NthValue(i,B);
          ConvertType::SetNthComponent(i,output,val);
        }
        return output;
      }
    };

    template< typename DataType >
    class ANTsR_Multiply
    {
    public:
      ANTsR_Multiply() {}
      ~ANTsR_Multiply() {}

      typedef itk::DefaultConvertPixelTraits<DataType> ConvertType;
      typedef itk::NumericTraits<DataType>             TraitsType;
      typedef typename TraitsType::ValueType           ValueType;
      typedef ANTsR_GetDataValue<DataType>             GetValueType;

      bool operator!=(const ANTsR_Multiply &) const
      {
        return false;
      }

      bool operator==(const ANTsR_Multiply & other) const
      {
        return !( *this != other );
      }

      inline DataType operator()(const DataType & A, const DataType & B ) const
      {
        unsigned int nComponents = std::max( TraitsType::GetLength(A),TraitsType::GetLength(B));
        DataType output;
        TraitsType::SetLength(output, nComponents);

        for (unsigned int i=0; i<nComponents; i++)
        {
          ValueType val = GetValueType::NthValue(i,A) * GetValueType::NthValue(i,B);
          ConvertType::SetNthComponent(i,output,val);
        }
        return output;
      }
    };

    template< typename DataType >
    class ANTsR_Divide
    {
    public:
      ANTsR_Divide() {}
      ~ANTsR_Divide() {}

      typedef itk::DefaultConvertPixelTraits<DataType> ConvertType;
      typedef itk::NumericTraits<DataType>             TraitsType;
      typedef typename TraitsType::ValueType           ValueType;
      typedef ANTsR_GetDataValue<DataType>             GetValueType;

      bool operator!=(const ANTsR_Divide &) const
      {
        return false;
      }

      bool operator==(const ANTsR_Divide & other) const
      {
        return !( *this != other );
      }

      inline DataType operator()(const DataType & A, const DataType & B ) const
      {
        unsigned int nComponents = std::max( TraitsType::GetLength(A),TraitsType::GetLength(B));
        DataType output;
        TraitsType::SetLength(output, nComponents);

        for (unsigned int i=0; i<nComponents; i++)
        {
          ValueType val = GetValueType::NthValue(i,A) / GetValueType::NthValue(i,B);
          ConvertType::SetNthComponent(i,output,val);
        }
        return output;
      }
    };

    template< typename DataType >
    class ANTsR_Pow
    {
    public:
      ANTsR_Pow() {}
      ~ANTsR_Pow() {}

      typedef itk::DefaultConvertPixelTraits<DataType> ConvertType;
      typedef itk::NumericTraits<DataType>             TraitsType;
      typedef typename TraitsType::ValueType           ValueType;
      typedef ANTsR_GetDataValue<DataType>             GetValueType;

      bool operator!=(const ANTsR_Pow &) const
      {
        return false;
      }

      bool operator==(const ANTsR_Pow & other) const
      {
        return !( *this != other );
      }

      inline DataType operator()(const DataType & A, const DataType & B ) const
      {
        unsigned int nComponents = std::max( TraitsType::GetLength(A),TraitsType::GetLength(B));
        DataType output;
        TraitsType::SetLength(output, nComponents);

        for (unsigned int i=0; i<nComponents; i++)
        {
          ValueType val = pow( GetValueType::NthValue(i,A), GetValueType::NthValue(i,B));
          ConvertType::SetNthComponent(i,output,val);
        }
        return output;
      }
    };

  }
  }


/*
  Integer division, as R does it: `/`, `%%` and `%/%` on an integer
  ("unsigned int" / "unsigned char") image are computed in double, as R
  promotes integers to double, and the result is returned as a float image
  (or a double image when the other operand is a double image). Computing
  them in the integer type truncates (5 / 2 == 2) and, for a zero divisor,
  raises SIGFPE and kills R. Casting the inputs to float instead would round
  unsigned int values above 2^24 and fractional R operands such as 0.3 before
  the calculation (3 %/% 0.3 gave 9, not 10); computing in double and
  rounding only the result avoids both.
*/
inline bool antsr_is_division_operator( const std::string & op )
{
  return ( op == "/" ) || ( op == "%%" ) || ( op == "%/%" );
}

inline bool antsr_is_integer_pixeltype( const std::string & pixeltype )
{
  return ( pixeltype == "unsigned int" ) || ( pixeltype == "unsigned char" );
}

template< class InputImageType, class OutputImageType >
SEXP antsr_cast_image( SEXP r_antsimage )
{
  typename OutputImageType::Pointer output =
    Rcpp::castSEXP< InputImageType, OutputImageType >( r_antsimage );
  return Rcpp::wrap( output );
}

template< class PixelType, unsigned int Dimension >
SEXP antsr_cast_to_double( SEXP r_antsimage, bool isVector )
{
  if ( isVector )
    {
    return antsr_cast_image< itk::VectorImage< PixelType, Dimension >,
                             itk::VectorImage< double, Dimension > >( r_antsimage );
    }
  return antsr_cast_image< itk::Image< PixelType, Dimension >,
                           itk::Image< double, Dimension > >( r_antsimage );
}

template< class PixelType >
SEXP antsr_cast_to_double( SEXP r_antsimage, unsigned int dimension, bool isVector )
{
  if ( dimension == 2 ) return antsr_cast_to_double< PixelType, 2 >( r_antsimage, isVector );
  if ( dimension == 3 ) return antsr_cast_to_double< PixelType, 3 >( r_antsimage, isVector );
  if ( dimension == 4 ) return antsr_cast_to_double< PixelType, 4 >( r_antsimage, isVector );
  Rcpp::stop( "Unsupported Dimension" );
}

// Returns r_antsimage as a double image when r_operator is a division operator
// and the image is integer-typed; otherwise returns r_antsimage unchanged.
template< class PixelType >
SEXP antsr_cast_to_float( SEXP r_antsimage, unsigned int dimension, bool isVector )
{
  if ( dimension == 2 )
    {
    return isVector ?
      antsr_cast_image< itk::VectorImage< PixelType, 2 >, itk::VectorImage< float, 2 > >( r_antsimage ) :
      antsr_cast_image< itk::Image< PixelType, 2 >, itk::Image< float, 2 > >( r_antsimage );
    }
  if ( dimension == 3 )
    {
    return isVector ?
      antsr_cast_image< itk::VectorImage< PixelType, 3 >, itk::VectorImage< float, 3 > >( r_antsimage ) :
      antsr_cast_image< itk::Image< PixelType, 3 >, itk::Image< float, 3 > >( r_antsimage );
    }
  if ( dimension == 4 )
    {
    return isVector ?
      antsr_cast_image< itk::VectorImage< PixelType, 4 >, itk::VectorImage< float, 4 > >( r_antsimage ) :
      antsr_cast_image< itk::Image< PixelType, 4 >, itk::Image< float, 4 > >( r_antsimage );
    }
  Rcpp::stop( "Unsupported Dimension" );
}

inline bool antsr_is_double_image( SEXP r_antsimage )
{
  if ( !Rf_isS4( r_antsimage ) )
    {
    return false;
    }
  Rcpp::S4 antsimage( r_antsimage );
  return Rcpp::as< std::string >( antsimage.slot( "pixeltype" ) ) == "double";
}

// Returns the double result of a promoted division as a float image. Results
// that are not double images (e.g. NA for an error) are returned unchanged.
inline SEXP antsr_division_result_to_float( SEXP r_result )
{
  if ( !antsr_is_double_image( r_result ) )
    {
    return r_result;
    }
  Rcpp::S4 result( r_result );
  unsigned int dimension = Rcpp::as< int >( result.slot( "dimension" ) );
  bool isVector = Rcpp::as< bool >( result.slot( "isVector" ) );
  return antsr_cast_to_float< double >( r_result, dimension, isVector );
}

inline SEXP antsr_promote_for_division( SEXP r_antsimage, SEXP r_operator )
{
  if ( !antsr_is_division_operator( Rcpp::as< std::string >( r_operator ) ) )
    {
    return r_antsimage;
    }
  Rcpp::S4 antsimage( r_antsimage );
  std::string pixeltype = Rcpp::as< std::string >( antsimage.slot( "pixeltype" ) );
  if ( !antsr_is_integer_pixeltype( pixeltype ) )
    {
    return r_antsimage;
    }
  unsigned int dimension = Rcpp::as< int >( antsimage.slot( "dimension" ) );
  bool isVector = Rcpp::as< bool >( antsimage.slot( "isVector" ) );
  if ( pixeltype == "unsigned int" )
    {
    return antsr_cast_to_double< unsigned int >( r_antsimage, dimension, isVector );
    }
  return antsr_cast_to_double< unsigned char >( r_antsimage, dimension, isVector );
}


template< class ImageType >
SEXP antsImageArithImageNumeric( SEXP r_antsimage, SEXP r_numeric, SEXP r_operator )
{
  //Rcpp::Rcout << "antsImageArithImageNumeric " << Rcpp::as< std::string >( r_operator ) << std::endl;

  typedef typename ImageType::PixelType PixelType;
  typedef typename ImageType::Pointer ImagePointerType;
  typedef itk::DefaultConvertPixelTraits<PixelType> PixelConvertType;

  ImagePointerType image = Rcpp::as<ImagePointerType>(r_antsimage);
  //PixelType numeric = Rcpp::as<PixelType>( r_numeric );

  Rcpp::S4 antsimage(r_antsimage);
  unsigned int nComponents = Rcpp::as<unsigned int>( antsimage.slot("components") );

  PixelType numeric;
  Rcpp::NumericVector numVec(r_numeric);

  if ( (numVec.length() != nComponents) && (numVec.length() != 1) ) {
    Rcpp::Rcout << "Constant must have one component or the same number of components as the image" << std::endl;
    return Rcpp::wrap(NA_REAL);
  }

  itk::NumericTraits<PixelType>::SetLength(numeric, nComponents);
  if ( numVec.length() == 1)
  {
    for ( unsigned int i=0; i<nComponents; i++) {
      PixelConvertType::SetNthComponent(i, numeric, numVec[0]);
    }
  }
  else
  {
    for ( unsigned int i=0; i<nComponents; i++) {
      PixelConvertType::SetNthComponent(i, numeric, numVec[i]);
    }
  }

  if ( Rcpp::as< std::string >( r_operator ) == "+" )
  {
    typedef itk::BinaryFunctorImageFilter<ImageType, ImageType, ImageType,
      itk::Functor::ANTsR_Add<PixelType>  > FilterType;

    typename FilterType::Pointer filter = FilterType::New();
    filter->SetInput1( image );
    filter->SetConstant2( numeric );
    filter->Update();
    typename ImageType::Pointer outImage = filter->GetOutput();

    return Rcpp::wrap(outImage);
  }
  else if ( Rcpp::as< std::string >( r_operator ) == "-" )
  {
    typedef itk::BinaryFunctorImageFilter<ImageType, ImageType, ImageType,
      itk::Functor::ANTsR_Subtract<PixelType>  > FilterType;

    typename FilterType::Pointer filter = FilterType::New();
    filter->SetInput1( image );
    filter->SetConstant2( numeric );
    filter->Update();
    typename ImageType::Pointer outImage = filter->GetOutput();

    return Rcpp::wrap(outImage);
  }
  else if ( Rcpp::as< std::string >( r_operator ) == "*" )
  {
    typedef itk::BinaryFunctorImageFilter<ImageType, ImageType, ImageType,
      itk::Functor::ANTsR_Multiply<PixelType>  > FilterType;

    typename FilterType::Pointer filter = FilterType::New();
    filter->SetInput1( image );
    filter->SetConstant2( numeric );
    filter->Update();
    typename ImageType::Pointer outImage = filter->GetOutput();

    return Rcpp::wrap(outImage);
  }
  else if ( Rcpp::as< std::string >( r_operator ) == "/" )
  {
    typedef itk::BinaryFunctorImageFilter<ImageType, ImageType, ImageType,
      itk::Functor::ANTsR_Divide<PixelType>  > FilterType;

    typename FilterType::Pointer filter = FilterType::New();
    filter->SetInput1( image );
    filter->SetConstant2( numeric );
    filter->Update();
    typename ImageType::Pointer outImage = filter->GetOutput();

    return Rcpp::wrap(outImage);
  }
  else if ( Rcpp::as< std::string >( r_operator ) == "%%" )
  {
    typedef itk::BinaryFunctorImageFilter<ImageType, ImageType, ImageType,
      itk::Functor::ANTsR_Mod<PixelType>  > FilterType;

    typename FilterType::Pointer filter = FilterType::New();
    filter->SetInput1( image );
    filter->SetConstant2( numeric );
    filter->Update();
    typename ImageType::Pointer outImage = filter->GetOutput();

    return Rcpp::wrap(outImage);
  }
  else if ( Rcpp::as< std::string >( r_operator ) == "%/%" )
  {
    typedef itk::BinaryFunctorImageFilter<ImageType, ImageType, ImageType,
      itk::Functor::ANTsR_IDiv<PixelType>  > FilterType;

    typename FilterType::Pointer filter = FilterType::New();
    filter->SetInput1( image );
    filter->SetConstant2( numeric );
    filter->Update();
    typename ImageType::Pointer outImage = filter->GetOutput();

    return Rcpp::wrap(outImage);
  }
  else if ( Rcpp::as< std::string >( r_operator ) == "^" )
  {
    typedef itk::BinaryFunctorImageFilter<ImageType, ImageType, ImageType,
      itk::Functor::ANTsR_Pow<PixelType>  > FilterType;

    typename FilterType::Pointer filter = FilterType::New();
    filter->SetInput1( image );
    filter->SetConstant2( numeric );
    filter->Update();
    typename ImageType::Pointer outImage = filter->GetOutput();

    return Rcpp::wrap(outImage);
  }

  Rcpp::Rcout << "Unsupported operator: " << Rcpp::as< std::string >( r_operator ) << std::endl;
  return Rcpp::wrap(NA_REAL);
}


//' Rcpp interface to antsImageArithImageNumeric
//'
//' Low-level Rcpp entry point for the ANTsRCore C++ routine \code{antsImageArithImageNumeric}.
//' @param r_antsimage S4 antsImage object passed to the C++ image routine.
//' @param r_numeric Numeric scalar or vector operand.
//' @param r_operator Character or integer operation code interpreted by the corresponding image, metric, or transform routine.
//' @return Return value from the underlying C++ routine.
//' @details
//' This function is generated by Rcpp and is exported for compatibility with ANTsR and other low-level callers. Most users should call the higher-level ANTsR wrapper that validates arguments and documents the supported workflow.
//' @keywords internal
// [[Rcpp::export]]
SEXP antsImageArithImageNumeric( SEXP r_antsimage, SEXP r_numeric, SEXP r_operator ) {
try
  {
  if( r_antsimage == NULL || r_numeric == NULL || r_operator == NULL )
    {
      Rcpp::Rcout << "Unspecified Arguments" << std::endl;
      return Rcpp::wrap( NA_REAL );
    }

  Rcpp::RObject promoted( antsr_promote_for_division( r_antsimage, r_operator ) );
  if ( promoted != r_antsimage )
    {
    return antsr_division_result_to_float(
      antsImageArithImageNumeric( promoted, r_numeric, r_operator ) );
    }

  Rcpp::S4 antsimage( r_antsimage ) ;
  std::string pixeltype = Rcpp::as< std::string >( antsimage.slot( "pixeltype" ) );
  unsigned int dimension = Rcpp::as< int >( antsimage.slot( "dimension" ) );
  bool isVector = Rcpp::as<bool>( antsimage.slot("isVector") );

  if( pixeltype == "double" )
    {
      typedef double PixelType;
      if( dimension == 4 )
        {
        const int ImageDimension = 4;
        typedef itk::Image< PixelType , ImageDimension >      ImageType;
        typedef itk::VectorImage< PixelType, ImageDimension > VectorImageType;
        return ( !isVector ) ?
          antsImageArithImageNumeric< ImageType >( r_antsimage, r_numeric, r_operator ) :
          antsImageArithImageNumeric< VectorImageType >( r_antsimage, r_numeric, r_operator );
        }
      else if( dimension == 3 )
        {
        const int ImageDimension = 3;
        typedef itk::Image< PixelType , ImageDimension >      ImageType;
        typedef itk::VectorImage< PixelType, ImageDimension > VectorImageType;
        return ( !isVector ) ?
          antsImageArithImageNumeric< ImageType >( r_antsimage, r_numeric, r_operator ) :
          antsImageArithImageNumeric< VectorImageType >( r_antsimage, r_numeric, r_operator );
        }
      else if( dimension == 2 )
        {
        const int ImageDimension = 2;
        typedef itk::Image< PixelType , ImageDimension >      ImageType;
        typedef itk::VectorImage< PixelType, ImageDimension > VectorImageType;
        return ( !isVector ) ?
          antsImageArithImageNumeric< ImageType >( r_antsimage, r_numeric, r_operator ) :
          antsImageArithImageNumeric< VectorImageType >( r_antsimage, r_numeric, r_operator );
        }
      else
        {
        Rcpp::Rcout << "Unsupported Dimension" << std::endl ;
        return Rcpp::wrap( NA_REAL ) ;
        }
    }
  else if( pixeltype == "float" )
      {
      typedef float PixelType;
      if( dimension == 4 )
        {
        const int ImageDimension = 4;
        typedef itk::Image< PixelType , ImageDimension >      ImageType;
        typedef itk::VectorImage< PixelType, ImageDimension > VectorImageType;
        return ( !isVector ) ?
          antsImageArithImageNumeric< ImageType >( r_antsimage, r_numeric, r_operator ) :
          antsImageArithImageNumeric< VectorImageType >( r_antsimage, r_numeric, r_operator );
        }
      else if( dimension == 3 )
        {
        const int ImageDimension = 3;
        typedef itk::Image< PixelType , ImageDimension >      ImageType;
        typedef itk::VectorImage< PixelType, ImageDimension > VectorImageType;
        return ( !isVector ) ?
          antsImageArithImageNumeric< ImageType >( r_antsimage, r_numeric, r_operator ) :
          antsImageArithImageNumeric< VectorImageType >( r_antsimage, r_numeric, r_operator );
        }
      else if( dimension == 2 )
        {
        const int ImageDimension = 2;
        typedef itk::Image< PixelType , ImageDimension >      ImageType;
        typedef itk::VectorImage< PixelType, ImageDimension > VectorImageType;
        return ( !isVector ) ?
          antsImageArithImageNumeric< ImageType >( r_antsimage, r_numeric, r_operator ) :
          antsImageArithImageNumeric< VectorImageType >( r_antsimage, r_numeric, r_operator );
        }
      else
        {
        Rcpp::Rcout << "Unsupported Dimension" << std::endl ;
        return Rcpp::wrap( NA_REAL ) ;
        }
      }
  else if( pixeltype == "unsigned int" )
    {
    typedef unsigned int PixelType;
    if( dimension == 4 )
      {
      const int ImageDimension = 4;
        typedef itk::Image< PixelType , ImageDimension >      ImageType;
        typedef itk::VectorImage< PixelType, ImageDimension > VectorImageType;
        return ( !isVector ) ?
          antsImageArithImageNumeric< ImageType >( r_antsimage, r_numeric, r_operator ) :
          antsImageArithImageNumeric< VectorImageType >( r_antsimage, r_numeric, r_operator );
      }
    else if( dimension == 3 )
      {
      const int ImageDimension = 3;
        typedef itk::Image< PixelType , ImageDimension >      ImageType;
        typedef itk::VectorImage< PixelType, ImageDimension > VectorImageType;
        return ( !isVector ) ?
          antsImageArithImageNumeric< ImageType >( r_antsimage, r_numeric, r_operator ) :
          antsImageArithImageNumeric< VectorImageType >( r_antsimage, r_numeric, r_operator );
      }
    else if( dimension == 2 )
      {
      const int ImageDimension = 2;
        typedef itk::Image< PixelType , ImageDimension >      ImageType;
        typedef itk::VectorImage< PixelType, ImageDimension > VectorImageType;
        return ( !isVector ) ?
          antsImageArithImageNumeric< ImageType >( r_antsimage, r_numeric, r_operator ) :
          antsImageArithImageNumeric< VectorImageType >( r_antsimage, r_numeric, r_operator );
      }
    else
      {
      Rcpp::Rcout << "Unsupported Dimension" << std::endl ;
      return Rcpp::wrap( NA_REAL ) ;
      }
    }
  else if( pixeltype == "unsigned char" )
    {
    typedef unsigned char PixelType;
    if( dimension == 4 )
      {
      const int ImageDimension = 4;
        typedef itk::Image< PixelType , ImageDimension >      ImageType;
        typedef itk::VectorImage< PixelType, ImageDimension > VectorImageType;
        return ( !isVector ) ?
          antsImageArithImageNumeric< ImageType >( r_antsimage, r_numeric, r_operator ) :
          antsImageArithImageNumeric< VectorImageType >( r_antsimage, r_numeric, r_operator );
      }
    else if( dimension == 3 )
      {
      const int ImageDimension = 3;
        typedef itk::Image< PixelType , ImageDimension >      ImageType;
        typedef itk::VectorImage< PixelType, ImageDimension > VectorImageType;
        return ( !isVector ) ?
          antsImageArithImageNumeric< ImageType >( r_antsimage, r_numeric, r_operator ) :
          antsImageArithImageNumeric< VectorImageType >( r_antsimage, r_numeric, r_operator );
      }
    else if( dimension == 2 )
      {
      const int ImageDimension = 2;
        typedef itk::Image< PixelType , ImageDimension >      ImageType;
        typedef itk::VectorImage< PixelType, ImageDimension > VectorImageType;
        return ( !isVector ) ?
          antsImageArithImageNumeric< ImageType >( r_antsimage, r_numeric, r_operator ) :
          antsImageArithImageNumeric< VectorImageType >( r_antsimage, r_numeric, r_operator );
      }
    else
    {
      Rcpp::Rcout << "Unsupported Dimension" << std::endl ;
      return Rcpp::wrap( NA_REAL ) ;
    }
  }

  }
catch( const std::exception& exc )
  {
    Rcpp::Rcout<< exc.what() << std::endl;
    return Rcpp::wrap( NA_REAL );
  }

// Never reached
return Rcpp::wrap( NA_REAL );

}

template< class ImageType >
SEXP antsImageArithNumericImage( SEXP r_numeric, SEXP r_antsimage, SEXP r_operator )
{
  //Rcpp::Rcout << "antsImageArithNumericImage " << Rcpp::as< std::string >( r_operator ) << std::endl;

  typedef typename ImageType::PixelType PixelType;
  typedef typename ImageType::Pointer ImagePointerType;
  typedef itk::DefaultConvertPixelTraits<PixelType> PixelConvertType;

  ImagePointerType image = Rcpp::as<ImagePointerType>(r_antsimage);
  //PixelType numeric = Rcpp::as<PixelType>( r_numeric );

  Rcpp::S4 antsimage(r_antsimage);
  unsigned int nComponents = Rcpp::as<unsigned int>( antsimage.slot("components") );

  PixelType numeric;
  Rcpp::NumericVector numVec(r_numeric);

  if ( (numVec.length() != nComponents) && (numVec.length() != 1) ) {
    Rcpp::Rcout << "Constant must have one component or the same number of components as the image" << std::endl;
    return Rcpp::wrap(NA_REAL);
  }

  itk::NumericTraits<PixelType>::SetLength(numeric, nComponents);
  if ( numVec.length() == 1)
  {
    for ( unsigned int i=0; i<nComponents; i++) {
      PixelConvertType::SetNthComponent(i, numeric, numVec[0]);
    }
  }
  else
  {
    for ( unsigned int i=0; i<nComponents; i++) {
      PixelConvertType::SetNthComponent(i, numeric, numVec[i]);
    }
  }

  if ( Rcpp::as< std::string >( r_operator ) == "+" )
  {
    typedef itk::BinaryFunctorImageFilter<ImageType, ImageType, ImageType,
      itk::Functor::ANTsR_Add<PixelType>  > FilterType;

    typename FilterType::Pointer filter = FilterType::New();
    filter->SetConstant1( numeric );
    filter->SetInput2( image );
    filter->Update();
    typename ImageType::Pointer outImage = filter->GetOutput();

    return Rcpp::wrap(outImage);
  }
  else if ( Rcpp::as< std::string >( r_operator ) == "-" )
  {
    typedef itk::BinaryFunctorImageFilter<ImageType, ImageType, ImageType,
      itk::Functor::ANTsR_Subtract<PixelType>  > FilterType;

    typename FilterType::Pointer filter = FilterType::New();
    filter->SetConstant1( numeric );
    filter->SetInput2( image );
    filter->Update();
    typename ImageType::Pointer outImage = filter->GetOutput();

    return Rcpp::wrap(outImage);
  }
  else if ( Rcpp::as< std::string >( r_operator ) == "*" )
  {
    typedef itk::BinaryFunctorImageFilter<ImageType, ImageType, ImageType,
      itk::Functor::ANTsR_Multiply<PixelType>  > FilterType;

    typename FilterType::Pointer filter = FilterType::New();
    filter->SetConstant1( numeric );
    filter->SetInput2( image );
    filter->Update();
    typename ImageType::Pointer outImage = filter->GetOutput();

    return Rcpp::wrap(outImage);
  }
  else if ( Rcpp::as< std::string >( r_operator ) == "/" )
  {
    typedef itk::BinaryFunctorImageFilter<ImageType, ImageType, ImageType,
      itk::Functor::ANTsR_Divide<PixelType>  > FilterType;

    typename FilterType::Pointer filter = FilterType::New();
    filter->SetConstant1( numeric );
    filter->SetInput2( image );
    filter->Update();
    typename ImageType::Pointer outImage = filter->GetOutput();

    return Rcpp::wrap(outImage);
  }
  else if ( Rcpp::as< std::string >( r_operator ) == "%%" )
  {
    typedef itk::BinaryFunctorImageFilter<ImageType, ImageType, ImageType,
      itk::Functor::ANTsR_Mod<PixelType>  > FilterType;

    typename FilterType::Pointer filter = FilterType::New();
    filter->SetConstant1( numeric );
    filter->SetInput2( image );
    filter->Update();
    typename ImageType::Pointer outImage = filter->GetOutput();

    return Rcpp::wrap(outImage);
  }
  else if ( Rcpp::as< std::string >( r_operator ) == "%/%" )
  {
    typedef itk::BinaryFunctorImageFilter<ImageType, ImageType, ImageType,
      itk::Functor::ANTsR_IDiv<PixelType>  > FilterType;

    typename FilterType::Pointer filter = FilterType::New();
    filter->SetInput2( image );
    filter->SetConstant1( numeric );
    filter->Update();
    typename ImageType::Pointer outImage = filter->GetOutput();

    return Rcpp::wrap(outImage);
  }
  else if ( Rcpp::as< std::string >( r_operator ) == "^" )
  {
    typedef itk::BinaryFunctorImageFilter<ImageType, ImageType, ImageType,
      itk::Functor::ANTsR_Pow<PixelType>  > FilterType;

    typename FilterType::Pointer filter = FilterType::New();
    filter->SetInput2( image );
    filter->SetConstant1( numeric );
    filter->Update();
    typename ImageType::Pointer outImage = filter->GetOutput();

    return Rcpp::wrap(outImage);

  }

  Rcpp::Rcout << "Unsupported operator: " << Rcpp::as< std::string >( r_operator ) << std::endl;
  return Rcpp::wrap(NA_REAL);
}

//' Rcpp interface to antsImageArithNumericImage
//'
//' Low-level Rcpp entry point for the ANTsRCore C++ routine \code{antsImageArithNumericImage}.
//' @param r_numeric Numeric scalar or vector operand.
//' @param r_antsimage S4 antsImage object passed to the C++ image routine.
//' @param r_operator Character or integer operation code interpreted by the corresponding image, metric, or transform routine.
//' @return Return value from the underlying C++ routine.
//' @details
//' This function is generated by Rcpp and is exported for compatibility with ANTsR and other low-level callers. Most users should call the higher-level ANTsR wrapper that validates arguments and documents the supported workflow.
//' @keywords internal
// [[Rcpp::export]]
SEXP antsImageArithNumericImage( SEXP r_numeric, SEXP r_antsimage, SEXP r_operator ) {
try
  {
  if( r_antsimage == NULL || r_numeric == NULL || r_operator == NULL )
    {
      Rcpp::Rcout << "Unspecified Arguments" << std::endl;
      return Rcpp::wrap( NA_REAL );
    }

  Rcpp::RObject promoted( antsr_promote_for_division( r_antsimage, r_operator ) );
  if ( promoted != r_antsimage )
    {
    return antsr_division_result_to_float(
      antsImageArithNumericImage( r_numeric, promoted, r_operator ) );
    }

  Rcpp::S4 antsimage( r_antsimage ) ;
  std::string pixeltype = Rcpp::as< std::string >( antsimage.slot( "pixeltype" ) );
  unsigned int dimension = Rcpp::as< int >( antsimage.slot( "dimension" ) );
  bool isVector = Rcpp::as<bool>( antsimage.slot("isVector"));

  if( pixeltype == "double" )
    {
      typedef double PixelType;
      if( dimension == 4 )
        {
        const int ImageDimension = 4;
        typedef itk::Image< PixelType , ImageDimension > ImageType;
        typedef itk::VectorImage<PixelType, ImageDimension> VectorImageType;
        return ( !isVector ) ?
          antsImageArithNumericImage<ImageType>( r_numeric, r_antsimage, r_operator) :
          antsImageArithNumericImage<VectorImageType>( r_numeric, r_antsimage, r_operator);
        }
      else if( dimension == 3 )
        {
        const int ImageDimension = 3;
        typedef itk::Image< PixelType , ImageDimension > ImageType;
        typedef itk::VectorImage<PixelType, ImageDimension> VectorImageType;
        return ( !isVector ) ?
          antsImageArithNumericImage<ImageType>( r_numeric, r_antsimage, r_operator) :
          antsImageArithNumericImage<VectorImageType>( r_numeric, r_antsimage, r_operator);
        }
      else if( dimension == 2 )
        {
        const int ImageDimension = 2;
        typedef itk::Image< PixelType , ImageDimension > ImageType;
        typedef itk::VectorImage<PixelType, ImageDimension> VectorImageType;
        return ( !isVector ) ?
          antsImageArithNumericImage<ImageType>( r_numeric, r_antsimage, r_operator) :
          antsImageArithNumericImage<VectorImageType>( r_numeric, r_antsimage, r_operator);
        }
      else
        {
        Rcpp::Rcout << "Unsupported Dimension" << std::endl ;
        return Rcpp::wrap( NA_REAL ) ;
        }
    }
  else if( pixeltype == "float" )
      {
      typedef float PixelType;
      if( dimension == 4 )
        {
        const int ImageDimension = 4;
          typedef itk::Image< PixelType , ImageDimension > ImageType;
          typedef itk::VectorImage<PixelType, ImageDimension> VectorImageType;
        return ( !isVector ) ?
          antsImageArithNumericImage<ImageType>( r_numeric, r_antsimage, r_operator) :
          antsImageArithNumericImage<VectorImageType>( r_numeric, r_antsimage, r_operator);
        }
      else if( dimension == 3 )
        {
        const int ImageDimension = 3;
        typedef itk::Image< PixelType , ImageDimension > ImageType;
        typedef itk::VectorImage<PixelType, ImageDimension> VectorImageType;
        return ( !isVector ) ?
          antsImageArithNumericImage<ImageType>( r_numeric, r_antsimage, r_operator) :
          antsImageArithNumericImage<VectorImageType>( r_numeric, r_antsimage, r_operator);
        }
      else if( dimension == 2 )
        {
        const int ImageDimension = 2;
        typedef itk::Image< PixelType , ImageDimension > ImageType;
        typedef itk::VectorImage<PixelType, ImageDimension> VectorImageType;
        return ( !isVector ) ?
          antsImageArithNumericImage<ImageType>( r_numeric, r_antsimage, r_operator) :
          antsImageArithNumericImage<VectorImageType>( r_numeric, r_antsimage, r_operator);
        }
      else
        {
        Rcpp::Rcout << "Unsupported Dimension" << std::endl ;
        return Rcpp::wrap( NA_REAL ) ;
        }
      }
  else if( pixeltype == "unsigned int" )
    {
    typedef unsigned int PixelType;
    if( dimension == 4 )
      {
      const int ImageDimension = 4;
        typedef itk::Image< PixelType , ImageDimension > ImageType;
        typedef itk::VectorImage<PixelType, ImageDimension> VectorImageType;
        return ( !isVector ) ?
          antsImageArithNumericImage<ImageType>( r_numeric, r_antsimage, r_operator) :
          antsImageArithNumericImage<VectorImageType>( r_numeric, r_antsimage, r_operator);
      }
    else if( dimension == 3 )
      {
      const int ImageDimension = 3;
        typedef itk::Image< PixelType , ImageDimension > ImageType;
        typedef itk::VectorImage<PixelType, ImageDimension> VectorImageType;
        return ( !isVector ) ?
          antsImageArithNumericImage<ImageType>( r_numeric, r_antsimage, r_operator) :
          antsImageArithNumericImage<VectorImageType>( r_numeric, r_antsimage, r_operator);
      }
    else if( dimension == 2 )
      {
      const int ImageDimension = 2;
        typedef itk::Image< PixelType , ImageDimension > ImageType;
        typedef itk::VectorImage<PixelType, ImageDimension> VectorImageType;
        return ( !isVector ) ?
          antsImageArithNumericImage<ImageType>( r_numeric, r_antsimage, r_operator) :
          antsImageArithNumericImage<VectorImageType>( r_numeric, r_antsimage, r_operator);
      }
    else
      {
      Rcpp::Rcout << "Unsupported Dimension" << std::endl ;
      return Rcpp::wrap( NA_REAL ) ;
      }
    }
  else if( pixeltype == "unsigned char" )
    {
    typedef unsigned char PixelType;
    if( dimension == 4 )
      {
      const int ImageDimension = 4;
        typedef itk::Image< PixelType , ImageDimension > ImageType;
        typedef itk::VectorImage<PixelType, ImageDimension> VectorImageType;
        return ( !isVector ) ?
          antsImageArithNumericImage<ImageType>( r_numeric, r_antsimage, r_operator) :
          antsImageArithNumericImage<VectorImageType>( r_numeric, r_antsimage, r_operator);
      }
    else if( dimension == 3 )
      {
      const int ImageDimension = 3;
        typedef itk::Image< PixelType , ImageDimension > ImageType;
        typedef itk::VectorImage<PixelType, ImageDimension> VectorImageType;
        return ( !isVector ) ?
          antsImageArithNumericImage<ImageType>( r_numeric, r_antsimage, r_operator) :
          antsImageArithNumericImage<VectorImageType>( r_numeric, r_antsimage, r_operator);
      }
    else if( dimension == 2 )
      {
      const int ImageDimension = 2;
        typedef itk::Image< PixelType , ImageDimension > ImageType;
        typedef itk::VectorImage<PixelType, ImageDimension> VectorImageType;
        return ( !isVector ) ?
          antsImageArithNumericImage<ImageType>( r_numeric, r_antsimage, r_operator) :
          antsImageArithNumericImage<VectorImageType>( r_numeric, r_antsimage, r_operator);
      }
    else
    {
      Rcpp::Rcout << "Unsupported Dimension" << std::endl ;
      return Rcpp::wrap( NA_REAL ) ;
    }
  }

  }
catch( const std::exception& exc )
  {
    Rcpp::Rcout<< exc.what() << std::endl;
    return Rcpp::wrap( NA_REAL );
  }

// Never reached
return Rcpp::wrap( NA_REAL );

}



template< class ImageType >
SEXP antsImageArithImageImage( SEXP r_antsimage1, SEXP r_antsimage2, SEXP r_operator )
{
  //Rcpp::Rcout << "antsImageArithImageImage " << Rcpp::as< std::string >( r_operator ) << std::endl;

  typedef typename ImageType::PixelType PixelType;
  typedef typename ImageType::Pointer ImagePointerType;

  ImagePointerType image1 = Rcpp::as<ImagePointerType>(r_antsimage1);
  ImagePointerType image2 = Rcpp::as<ImagePointerType>(r_antsimage2);

  if( !image1.IsNotNull() || !image2.IsNotNull() ) {
    return Rcpp::wrap(NA_REAL);
  }

  if ( Rcpp::as< std::string >( r_operator ) == "+" )
  {
    typedef itk::BinaryFunctorImageFilter<ImageType, ImageType, ImageType,
      itk::Functor::ANTsR_Add<PixelType>  > FilterType;

    typename FilterType::Pointer filter = FilterType::New();
    filter->SetInput1( image1 );
    filter->SetInput2( image2 );
    filter->Update();
    typename ImageType::Pointer outImage = filter->GetOutput();

    return Rcpp::wrap(outImage);
  }
  else if ( Rcpp::as< std::string >( r_operator ) == "-" )
  {
    typedef itk::BinaryFunctorImageFilter<ImageType, ImageType, ImageType,
      itk::Functor::ANTsR_Subtract<PixelType>  > FilterType;

    typename FilterType::Pointer filter = FilterType::New();
    filter->SetInput1( image1 );
    filter->SetInput2( image2 );
    filter->Update();
    typename ImageType::Pointer outImage = filter->GetOutput();

    return Rcpp::wrap(outImage);
  }
  else if ( Rcpp::as< std::string >( r_operator ) == "*" )
  {
    typedef itk::BinaryFunctorImageFilter<ImageType, ImageType, ImageType,
      itk::Functor::ANTsR_Multiply<PixelType>  > FilterType;

    typename FilterType::Pointer filter = FilterType::New();
    filter->SetInput1( image1 );
    filter->SetInput2( image2 );
    filter->Update();
    typename ImageType::Pointer outImage = filter->GetOutput();

    return Rcpp::wrap(outImage);
  }
  else if ( Rcpp::as< std::string >( r_operator ) == "/" )
  {
    typedef itk::BinaryFunctorImageFilter<ImageType, ImageType, ImageType,
      itk::Functor::ANTsR_Divide<PixelType>  > FilterType;

    typename FilterType::Pointer filter = FilterType::New();
    filter->SetInput1( image1 );
    filter->SetInput2( image2 );
    filter->Update();
    typename ImageType::Pointer outImage = filter->GetOutput();

    return Rcpp::wrap(outImage);
  }
  else if ( Rcpp::as< std::string >( r_operator ) == "%%" )
  {
    typedef itk::BinaryFunctorImageFilter<ImageType, ImageType, ImageType,
      itk::Functor::ANTsR_Mod<PixelType>  > FilterType;

    typename FilterType::Pointer filter = FilterType::New();
    filter->SetInput1( image1 );
    filter->SetInput2( image2 );
    filter->Update();
    typename ImageType::Pointer outImage = filter->GetOutput();

    return Rcpp::wrap(outImage);
  }
  else if ( Rcpp::as< std::string >( r_operator ) == "%/%" )
  {
    typedef itk::BinaryFunctorImageFilter<ImageType, ImageType, ImageType,
      itk::Functor::ANTsR_IDiv<PixelType>  > FilterType;

    typename FilterType::Pointer filter = FilterType::New();
    filter->SetInput1( image1 );
    filter->SetInput2( image2 );
    filter->Update();
    typename ImageType::Pointer outImage = filter->GetOutput();

    return Rcpp::wrap(outImage);
  }
  else if ( Rcpp::as< std::string >( r_operator ) == "^" )
  {
    typedef itk::BinaryFunctorImageFilter<ImageType, ImageType, ImageType,
      itk::Functor::ANTsR_Pow<PixelType>  > FilterType;

    typename FilterType::Pointer filter = FilterType::New();
    filter->SetInput1( image1 );
    filter->SetInput2( image2 );
    filter->Update();
    typename ImageType::Pointer outImage = filter->GetOutput();

    return Rcpp::wrap(outImage);

  }

  Rcpp::Rcout << "Unsupported operator: " << Rcpp::as< std::string >( r_operator ) << std::endl;
  return Rcpp::wrap(NA_REAL);
}

//' Rcpp interface to antsImageArithImageImage
//'
//' Low-level Rcpp entry point for the ANTsRCore C++ routine \code{antsImageArithImageImage}.
//' @param r_antsimage1 First S4 antsImage object; must be compatible with the second image for pixel type and dimension.
//' @param r_antsimage2 Second S4 antsImage object; must match the first image where the operation requires matching geometry.
//' @param r_operator Character or integer operation code interpreted by the corresponding image, metric, or transform routine.
//' @return Return value from the underlying C++ routine.
//' @details
//' This function is generated by Rcpp and is exported for compatibility with ANTsR and other low-level callers. Most users should call the higher-level ANTsR wrapper that validates arguments and documents the supported workflow.
//' @keywords internal
// [[Rcpp::export]]
SEXP antsImageArithImageImage( SEXP r_antsimage1, SEXP r_antsimage2, SEXP r_operator ) {
try
  {
  if( r_antsimage1 == NULL || r_antsimage2 == NULL || r_operator == NULL )
    {
      Rcpp::Rcout << "Unspecified Arguments" << std::endl;
      return Rcpp::wrap( NA_REAL );
    }

  Rcpp::S4 antsimage1(r_antsimage1);
  unsigned int nComponents = Rcpp::as<unsigned int>( antsimage1.slot("components") );
  bool isVector = Rcpp::as<bool>( antsimage1.slot("isVector") );

  Rcpp::S4 antsimage2(r_antsimage2);
  unsigned int nComponents2 = Rcpp::as<unsigned int>( antsimage2.slot("components") );
  bool isVector2 = Rcpp::as<bool>( antsimage2.slot("isVector") );

  if ( isVector != isVector2 ) {
    Rcpp::Rcout << "Both images must of of same type (scalar or vector)" << std::endl;
    return(Rcpp::wrap(NA_REAL));
  }

  if ( nComponents > 1 ) {
    if ( (nComponents2 != nComponents) && (nComponents2 != 1)) {
      Rcpp::Rcout << "Both images must have same number of components or one component" << std::endl;
      return(Rcpp::wrap(NA_REAL));
    }
  }
  if ( nComponents2 > 1 ) {
    if ( (nComponents2 != nComponents) && (nComponents != 1)) {
      Rcpp::Rcout << "Both images must have same number of components or one component" << std::endl;
      return(Rcpp::wrap(NA_REAL));
    }
  }

  std::string pixeltype = Rcpp::as< std::string >( antsimage1.slot( "pixeltype" ) );
  unsigned int dimension = Rcpp::as< int >( antsimage1.slot( "dimension" ) );

  std::string pixeltype2 = Rcpp::as< std::string >( antsimage2.slot( "pixeltype" ) );

  Rcpp::RObject promoted1( antsr_promote_for_division( r_antsimage1, r_operator ) );
  Rcpp::RObject promoted2( antsr_promote_for_division( r_antsimage2, r_operator ) );
  if ( ( promoted1 != r_antsimage1 ) || ( promoted2 != r_antsimage2 ) )
    {
    // Scalar image conversion accepts mixed pixel types. Vector image conversion
    // requires both inputs to already have the computation pixel type.
    if ( isVector && pixeltype == "float" )
      {
      promoted1 = antsr_cast_to_double< float >( r_antsimage1, dimension, true );
      }
    if ( isVector && pixeltype2 == "float" )
      {
      promoted2 = antsr_cast_to_double< float >( r_antsimage2, dimension, true );
      }

    Rcpp::RObject result( antsImageArithImageImage( promoted1, promoted2, r_operator ) );
    if ( pixeltype == "double" || pixeltype2 == "double" )
      {
      return result;
      }
    return antsr_division_result_to_float( result );
    }

  pixeltype = pixeltype_highest_precision( pixeltype, pixeltype2 );
  //Rcpp::Rcout << "Arith returning pixeltype: " << pixeltype << std::endl;

if( pixeltype == "double" )
    {
      typedef double PixelType;
      if( dimension == 4 )
        {
        const int ImageDimension = 4;
        typedef itk::Image< PixelType , ImageDimension > ImageType;
        typedef itk::VectorImage<PixelType, ImageDimension> VectorImageType;
        return ( !isVector) ?
          antsImageArithImageImage<ImageType>( r_antsimage1, r_antsimage2, r_operator ) :
          antsImageArithImageImage<VectorImageType>( r_antsimage1, r_antsimage2, r_operator );
        }
      else if( dimension == 3 )
        {
        const int ImageDimension = 3;
        typedef itk::Image< PixelType , ImageDimension > ImageType;
        typedef itk::VectorImage<PixelType, ImageDimension> VectorImageType;
        return ( !isVector) ?
          antsImageArithImageImage<ImageType>( r_antsimage1, r_antsimage2, r_operator ) :
          antsImageArithImageImage<VectorImageType>( r_antsimage1, r_antsimage2, r_operator );
        }
      else if( dimension == 2 )
        {
        const int ImageDimension = 2;
        typedef itk::Image< PixelType , ImageDimension > ImageType;
        typedef itk::VectorImage<PixelType, ImageDimension> VectorImageType;
        return ( !isVector) ?
          antsImageArithImageImage<ImageType>( r_antsimage1, r_antsimage2, r_operator ) :
          antsImageArithImageImage<VectorImageType>( r_antsimage1, r_antsimage2, r_operator );
        }
      else
        {
        Rcpp::Rcout << "Unsupported Dimension" << std::endl ;
        return Rcpp::wrap( NA_REAL ) ;
        }
    }
else if( pixeltype == "float" )
    {
      typedef float PixelType;
      if( dimension == 4 )
        {
        const int ImageDimension = 4;
        typedef itk::Image< PixelType , ImageDimension > ImageType;
        typedef itk::VectorImage<PixelType, ImageDimension> VectorImageType;
        return ( !isVector) ?
          antsImageArithImageImage<ImageType>( r_antsimage1, r_antsimage2, r_operator ) :
          antsImageArithImageImage<VectorImageType>( r_antsimage1, r_antsimage2, r_operator );
        }
      else if( dimension == 3 )
        {
        const int ImageDimension = 3;
        typedef itk::Image< PixelType , ImageDimension > ImageType;
        typedef itk::VectorImage<PixelType, ImageDimension> VectorImageType;
        return ( !isVector) ?
          antsImageArithImageImage<ImageType>( r_antsimage1, r_antsimage2, r_operator ) :
          antsImageArithImageImage<VectorImageType>( r_antsimage1, r_antsimage2, r_operator );
        }
      else if( dimension == 2 )
        {
        const int ImageDimension = 2;
          typedef itk::Image< PixelType , ImageDimension > ImageType;
          typedef itk::VectorImage<PixelType, ImageDimension> VectorImageType;
          return ( !isVector) ?
            antsImageArithImageImage<ImageType>( r_antsimage1, r_antsimage2, r_operator ) :
            antsImageArithImageImage<VectorImageType>( r_antsimage1, r_antsimage2, r_operator );
        }
      else
        {
        Rcpp::Rcout << "Unsupported Dimension" << std::endl ;
        return Rcpp::wrap( NA_REAL ) ;
        }
    }
else if( pixeltype == "unsigned int" )
    {
      typedef unsigned int PixelType;
      if( dimension == 4 )
        {
        const int ImageDimension = 4;
        typedef itk::Image< PixelType , ImageDimension > ImageType;
        typedef itk::VectorImage<PixelType, ImageDimension> VectorImageType;
        return ( !isVector) ?
          antsImageArithImageImage<ImageType>( r_antsimage1, r_antsimage2, r_operator ) :
          antsImageArithImageImage<VectorImageType>( r_antsimage1, r_antsimage2, r_operator );
        }
      else if( dimension == 3 )
        {
        const int ImageDimension = 3;
        typedef itk::Image< PixelType , ImageDimension > ImageType;
        typedef itk::VectorImage<PixelType, ImageDimension> VectorImageType;
        return ( !isVector) ?
          antsImageArithImageImage<ImageType>( r_antsimage1, r_antsimage2, r_operator ) :
          antsImageArithImageImage<VectorImageType>( r_antsimage1, r_antsimage2, r_operator );
        }
      else if( dimension == 2 )
        {
        const int ImageDimension = 2;
        typedef itk::Image< PixelType , ImageDimension > ImageType;
        typedef itk::VectorImage<PixelType, ImageDimension> VectorImageType;
        return ( !isVector) ?
          antsImageArithImageImage<ImageType>( r_antsimage1, r_antsimage2, r_operator ) :
          antsImageArithImageImage<VectorImageType>( r_antsimage1, r_antsimage2, r_operator );
        }
      else
        {
        Rcpp::Rcout << "Unsupported Dimension" << std::endl ;
        return Rcpp::wrap( NA_REAL ) ;
        }
    }
  else if( pixeltype == "unsigned char" )
    {
    typedef unsigned char PixelType;
      if( dimension == 4 )
        {
        const int ImageDimension = 4;
        typedef itk::Image< PixelType , ImageDimension > ImageType;
        typedef itk::VectorImage<PixelType, ImageDimension> VectorImageType;
        return ( !isVector) ?
          antsImageArithImageImage<ImageType>( r_antsimage1, r_antsimage2, r_operator ) :
          antsImageArithImageImage<VectorImageType>( r_antsimage1, r_antsimage2, r_operator );
        }
      else if( dimension == 3 )
        {
        const int ImageDimension = 3;
        typedef itk::Image< PixelType , ImageDimension > ImageType;
        typedef itk::VectorImage<PixelType, ImageDimension> VectorImageType;
        return ( !isVector) ?
          antsImageArithImageImage<ImageType>( r_antsimage1, r_antsimage2, r_operator ) :
          antsImageArithImageImage<VectorImageType>( r_antsimage1, r_antsimage2, r_operator );
        }
      else if( dimension == 2 )
        {
        const int ImageDimension = 2;
        typedef itk::Image< PixelType , ImageDimension > ImageType;
        typedef itk::VectorImage<PixelType, ImageDimension> VectorImageType;
        return ( !isVector) ?
          antsImageArithImageImage<ImageType>( r_antsimage1, r_antsimage2, r_operator ) :
          antsImageArithImageImage<VectorImageType>( r_antsimage1, r_antsimage2, r_operator );
        }
      else
      {
        Rcpp::Rcout << "Unsupported Dimension" << std::endl ;
        return Rcpp::wrap( NA_REAL ) ;
      }
    }

  }
catch( const std::exception& exc )
  {
    Rcpp::Rcout<< exc.what() << std::endl;
    return Rcpp::wrap( NA_REAL );
  }

// Never reached
return Rcpp::wrap( NA_REAL );

}
