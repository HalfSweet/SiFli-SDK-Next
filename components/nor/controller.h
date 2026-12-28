#ifndef SF_NOR_CONTROLLER_H
#define SF_NOR_CONTROLLER_H

#include "register.h"

/* The MPI controller of the NOR that this image boots from. */
#if SF_NOR_MPI == 3
#define SF_NOR hwp_mpi3
#else
#define SF_NOR hwp_mpi2
#endif

#endif
