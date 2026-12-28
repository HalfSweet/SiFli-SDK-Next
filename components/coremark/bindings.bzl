"""One timed workload per image. Both seed sets use the same iteration count."""

def coremark_bindings(instances):
    """Generate the configured number of iterations for the application."""
    if len(instances) != 1:
        fail("Select one CoreMark instance per image")
    count = instances.values()[0]["config"]["iterations"]
    return ["const uint32_t sf_coremark_iterations = {}U;".format(count)]
